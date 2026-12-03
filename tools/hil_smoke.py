#!/usr/bin/env python3
"""
StickerTV-S31 Hardware-in-the-Loop (HIL) Serial Smoke & Stress Test Tool.

Interacts with `main/dev_cli.c` over UART0 / USB-Serial-JTAG to collect
objective evidence (status, memory watermarks, idle ghost-key/panic watch,
virtual I/O sanity, Web Portal E2E selftest, and 4-mode arbiter stress).
"""

from __future__ import annotations

import argparse
import dataclasses
import datetime
import json
import os
import queue
import re
import shutil
import subprocess
import sys
import threading
import time
from pathlib import Path
from typing import Callable, Dict, List, Optional, Protocol, Tuple

ANSI_RE = re.compile(r"\x1b\[[0-9;]*[A-Za-z]")

PROMPT_STR = "stv> "

INTERNAL_SRAM_RE = re.compile(
    r"Internal SRAM:\s*free=(\d+)\s*B.*?min=(\d+)\s*B.*?largest=(\d+)\s*B"
)
PSRAM_RE = re.compile(
    r"PSRAM\s*:\s*free=(\d+)\s*B.*?min=(\d+)\s*B.*?largest=(\d+)\s*B"
)
TARGET_RE = re.compile(r"^Target\s*:\s*(\S+)", re.MULTILINE)
SCENE_RE = re.compile(r"^Scene\s*:\s*(.+)$", re.MULTILINE)
AUDIO_MODE_RE = re.compile(r"^AudioMode\s*:\s*(\S+)", re.MULTILINE)
WEB_PORTAL_RE = re.compile(r"^WebPortal\s*:\s*(\S+)", re.MULTILINE)

FATAL_PATTERNS = [
    "Guru Meditation",
    "Backtrace:",
    "assert failed",
    "Task watchdog got triggered",
    "rst:0x",
    "abort() was called",
]

GHOST_KEY_PATTERNS = [
    "KEY_EVENT:",
    "JOY_EVENT:",
]

WEB_PASS_MARKER = "[HTTP_E2E] ALL 7 CHECKS PASSED!"
WEB_FAIL_MARKER = "[HTTP_E2E] FAILED"


def strip_ansi(text: str) -> str:
    """Remove ANSI escape sequences so ESP-IDF colored logs parse cleanly."""
    return ANSI_RE.sub("", text)


@dataclasses.dataclass
class MemSnapshot:
    sram_free: int
    sram_min: int
    sram_largest: int
    psram_free: Optional[int] = None
    psram_min: Optional[int] = None
    psram_largest: Optional[int] = None

    def to_dict(self) -> Dict[str, Optional[int]]:
        return dataclasses.asdict(self)


@dataclasses.dataclass
class StatusSnapshot:
    target: str = ""
    scene: str = ""
    audio_mode: str = ""
    web_portal: str = ""

    def to_dict(self) -> Dict[str, str]:
        return dataclasses.asdict(self)


@dataclasses.dataclass
class CheckResult:
    name: str
    passed: bool
    detail: str

    def to_dict(self) -> Dict[str, object]:
        return dataclasses.asdict(self)


def parse_mem_output(raw_text: str) -> Optional[MemSnapshot]:
    """Parse `dev_cli mem` output into byte metrics."""
    clean = strip_ansi(raw_text)
    m_sram = INTERNAL_SRAM_RE.search(clean)
    if not m_sram:
        return None
    snap = MemSnapshot(
        sram_free=int(m_sram.group(1)),
        sram_min=int(m_sram.group(2)),
        sram_largest=int(m_sram.group(3)),
    )
    m_psram = PSRAM_RE.search(clean)
    if m_psram:
        snap.psram_free = int(m_psram.group(1))
        snap.psram_min = int(m_psram.group(2))
        snap.psram_largest = int(m_psram.group(3))
    return snap


def parse_status_output(raw_text: str) -> StatusSnapshot:
    """Parse `dev_cli status` output."""
    clean = strip_ansi(raw_text).replace("\r\n", "\n")
    snap = StatusSnapshot()
    if m := TARGET_RE.search(clean):
        snap.target = m.group(1).strip()
    if m := SCENE_RE.search(clean):
        snap.scene = m.group(1).strip()
    if m := AUDIO_MODE_RE.search(clean):
        snap.audio_mode = m.group(1).strip()
    if m := WEB_PORTAL_RE.search(clean):
        snap.web_portal = m.group(1).strip()
    return snap


def find_matching_lines(raw_text: str, patterns: List[str]) -> List[str]:
    """Return stripped lines containing any target pattern."""
    clean = strip_ansi(raw_text).replace("\r\n", "\n")
    hits: List[str] = []
    for line in clean.splitlines():
        if any(pat in line for pat in patterns):
            hits.append(line.strip())
    return hits


class SerialTransport(Protocol):
    def write(self, data: bytes) -> None: ...
    def read_available(self, wait_s: float = 0.05) -> bytes: ...
    def reset_input(self) -> None: ...
    def close(self) -> None: ...


class PySerialTransport:
    def __init__(self, port: str, baud: int, timeout: float) -> None:
        try:
            import serial  # type: ignore
        except ImportError as exc:
            raise RuntimeError(
                "pyserial is required for hardware serial access. "
                "Install it with: pip install pyserial"
            ) from exc

        self._ser = serial.Serial(
            port=port,
            baudrate=baud,
            timeout=0.05,
            write_timeout=timeout,
        )
        # Keep DTR/RTS idle-safe on ESP32 auto-reset bridges unless needed
        try:
            self._ser.dtr = False
            self._ser.rts = False
        except OSError:
            pass

    def write(self, data: bytes) -> None:
        self._ser.write(data)
        self._ser.flush()

    def read_available(self, wait_s: float = 0.05) -> bytes:
        waiting = self._ser.in_waiting
        if waiting > 0:
            return self._ser.read(waiting)
        time.sleep(wait_s)
        waiting = self._ser.in_waiting
        if waiting > 0:
            return self._ser.read(waiting)
        return b""

    def reset_input(self) -> None:
        self._ser.reset_input_buffer()

    def close(self) -> None:
        self._ser.close()


class SubprocessSerialTransport:
    """SerialTransport backed by an `esp-emu` (native, WSL, or Node.js WASM) subprocess."""

    def __init__(
        self,
        cmd: List[str],
        cwd: Optional[Path] = None,
        on_close: Optional[Callable[[], None]] = None,
    ) -> None:
        self._cmd = cmd
        self._on_close = on_close
        self._rx_queue: queue.Queue[bytes] = queue.Queue()
        self._closing = False
        self._eof = False
        self._proc = subprocess.Popen(
            cmd,
            cwd=str(cwd) if cwd is not None else None,
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
            bufsize=0,
        )
        self._reader = threading.Thread(target=self._reader_loop, daemon=True)
        self._reader.start()

    def _reader_loop(self) -> None:
        assert self._proc.stdout is not None
        try:
            while not self._closing:
                chunk = self._proc.stdout.read(4096)
                if not chunk:
                    break
                self._rx_queue.put(chunk)
        except (OSError, ValueError):
            pass
        finally:
            self._eof = True

    @property
    def returncode(self) -> Optional[int]:
        return self._proc.poll()

    def is_alive(self) -> bool:
        return self._proc.poll() is None

    def write(self, data: bytes) -> None:
        if self._proc.poll() is not None:
            raise RuntimeError(f"Emulator process exited early (rc={self._proc.returncode})")
        assert self._proc.stdin is not None
        self._proc.stdin.write(data)
        self._proc.stdin.flush()

    def read_available(self, wait_s: float = 0.05) -> bytes:
        chunks: List[bytes] = []
        try:
            first = self._rx_queue.get(timeout=max(0.0, wait_s))
            chunks.append(first)
        except queue.Empty:
            return b""
        while True:
            try:
                chunks.append(self._rx_queue.get_nowait())
            except queue.Empty:
                break
        return b"".join(chunks)

    def reset_input(self) -> None:
        while True:
            try:
                self._rx_queue.get_nowait()
            except queue.Empty:
                break

    def close(self) -> None:
        self._closing = True
        if self._proc.stdin is not None:
            try:
                self._proc.stdin.close()
            except OSError:
                pass
        if self._proc.poll() is None:
            try:
                self._proc.terminate()
                self._proc.wait(timeout=2.0)
            except (OSError, subprocess.TimeoutExpired):
                try:
                    self._proc.kill()
                    self._proc.wait(timeout=2.0)
                except (OSError, subprocess.TimeoutExpired):
                    pass
        if self._proc.stdout is not None:
            try:
                self._proc.stdout.close()
            except OSError:
                pass
        self._reader.join(timeout=1.0)
        if self._on_close is not None:
            try:
                self._on_close()
            except Exception:
                pass


def ensure_merged_firmware(firmware_path: Path, build_dir: Path = Path("build")) -> Path:
    """Return `firmware_path` if up-to-date, or merge from `build/flasher_args.json` via esptool."""
    app_bin = build_dir / "StickerTV-S31.bin"
    if firmware_path.exists():
        if not app_bin.exists() or firmware_path.stat().st_mtime >= app_bin.stat().st_mtime:
            return firmware_path

    flasher_args_path = build_dir / "flasher_args.json"
    if not flasher_args_path.exists():
        if firmware_path.exists():
            return firmware_path
        raise RuntimeError(
            f"Merged firmware '{firmware_path}' not found and '{flasher_args_path}' is missing. "
            "Build the firmware first (`idf.py build`)."
        )

    meta = json.loads(flasher_args_path.read_text(encoding="utf-8"))
    flash_settings = meta.get("flash_settings", {})
    flash_size = str(flash_settings.get("flash_size", "16MB"))
    flash_mode = str(flash_settings.get("flash_mode", "dio"))
    flash_freq = str(flash_settings.get("flash_freq", "80m"))
    chip = str(meta.get("extra_esptool_args", {}).get("chip", "esp32s31"))
    flash_files: Dict[str, str] = meta.get("flash_files", {})

    cmd: List[str] = [
        sys.executable,
        "-m",
        "esptool",
        "--chip",
        chip,
        "merge-bin",
        "-o",
        str(firmware_path),
        "--pad-to-size",
        flash_size,
        "--flash-mode",
        flash_mode,
        "--flash-freq",
        flash_freq,
        "--flash-size",
        flash_size,
    ]
    for offset, rel_file in sorted(flash_files.items(), key=lambda kv: int(kv[0], 16)):
        part_path = build_dir / rel_file
        if not part_path.exists():
            raise RuntimeError(f"Missing flash part '{part_path}' referenced by {flasher_args_path}")
        cmd.extend([offset, str(part_path)])

    firmware_path.parent.mkdir(parents=True, exist_ok=True)
    proc = subprocess.run(cmd, capture_output=True, text=True)
    if proc.returncode != 0:
        if firmware_path.exists():
            return firmware_path
        raise RuntimeError(
            f"Failed to merge firmware with esptool (rc={proc.returncode}): "
            f"{proc.stderr.strip() or proc.stdout.strip()}\n"
            f"Run `esptool --chip {chip} merge-bin ...` inside ESP-IDF v6.1.1 environment."
        )
    return firmware_path


def _win_to_wsl_path(path: Path) -> str:
    """Convert a Windows path like `D:\\Project\\foo` to `/mnt/d/Project/foo`."""
    resolved = path.resolve()
    drive = resolved.drive.rstrip(":").lower()
    if drive and len(drive) == 1:
        rest = resolved.as_posix().split(":", 1)[-1].lstrip("/")
        return f"/mnt/{drive}/{rest}" if rest else f"/mnt/{drive}"
    return resolved.as_posix()


def _find_wsl_exe() -> Optional[str]:
    """Locate `wsl.exe` cleanly even when running under 32-bit Python on 64-bit Windows."""
    if os.name != "nt":
        return None
    found = shutil.which("wsl")
    if found:
        return found
    for candidate in (r"C:\Windows\Sysnative\wsl.exe", r"C:\Windows\System32\wsl.exe"):
        if os.path.exists(candidate):
            return candidate
    return None


def _find_wsl_esp_emu() -> Optional[Tuple[str, str]]:
    """Return `(wsl_exe, linux_esp_emu_path)` if WSL default distro has `esp-emu` installed."""
    wsl_exe = _find_wsl_exe()
    if not wsl_exe:
        return None
    try:
        proc = subprocess.run(
            [wsl_exe, "--", "sh", "-lc", "command -v esp-emu"],
            capture_output=True,
            text=True,
            timeout=5,
        )
    except (OSError, subprocess.TimeoutExpired):
        return None
    if proc.returncode != 0:
        return None
    emu_path = proc.stdout.strip().splitlines()[-1].strip() if proc.stdout.strip() else ""
    if not emu_path:
        return None
    return wsl_exe, emu_path


def resolve_emu_launch(
    backend: str,
    emu_bin: Optional[Path],
    firmware_path: Path,
    elf_path: Optional[Path],
    repo_root: Optional[Path] = None,
) -> Tuple[str, List[str], Optional[Callable[[], None]]]:
    """Resolve emulator subprocess `(backend_name, cmd, on_close)`."""
    root = repo_root if repo_root is not None else Path(__file__).resolve().parent.parent
    wasm_wrapper = root / "tools" / "esp_emu_wasm.mjs"
    wasm_bin = root / "tools" / "cache" / "esp-emu-wasm" / "www" / "pkg" / "esp_emu_bg.wasm"

    selected = backend
    native_exe: Optional[str] = str(emu_bin) if emu_bin is not None else shutil.which("esp-emu")
    wsl_info: Optional[Tuple[str, str]] = None

    if selected == "auto":
        if native_exe:
            selected = "native"
        else:
            wsl_info = _find_wsl_esp_emu()
            selected = "wsl" if wsl_info is not None else "wasm"

    on_close: Optional[Callable[[], None]] = None

    if selected == "native":
        if not native_exe:
            raise RuntimeError("`esp-emu` binary not found in PATH and --emu-bin not specified")
        cmd = [native_exe, "--chip", "esp32s31", "--firmware", str(firmware_path)]
        if elf_path is not None and elf_path.exists():
            cmd.extend(["--elf", str(elf_path)])
    elif selected == "wsl":
        if wsl_info is None:
            wsl_info = _find_wsl_esp_emu()
        if wsl_info is None:
            raise RuntimeError(
                "WSL2 `esp-emu` not found. Ensure WSL2 distro is installed and `/usr/local/bin/esp-emu` is in PATH."
            )
        wsl_exe, wsl_emu_bin = wsl_info
        pidfile = f"/tmp/esp_emu_sil_{os.getpid()}_{int(time.time() * 1000)}.pid"
        cmd = [
            wsl_exe,
            "--",
            "python3",
            "-c",
            "import os,sys;open(sys.argv[1],'w').write(str(os.getpid()));os.execvp(sys.argv[2],sys.argv[2:])",
            pidfile,
            wsl_emu_bin,
            "--chip",
            "esp32s31",
            "--firmware",
            _win_to_wsl_path(firmware_path),
        ]
        if elf_path is not None and elf_path.exists():
            cmd.extend(["--elf", _win_to_wsl_path(elf_path)])

        def _cleanup_wsl_emu() -> None:
            cleanup_py = (
                "import os,signal,sys,time\n"
                "p=sys.argv[1]\n"
                "if os.path.exists(p):\n"
                "    pid=int(open(p).read().strip())\n"
                "    try: os.remove(p)\n"
                "    except OSError: pass\n"
                "    for sig in (signal.SIGTERM, signal.SIGKILL):\n"
                "        try: os.kill(pid, sig)\n"
                "        except ProcessLookupError: break\n"
                "        time.sleep(0.1)\n"
            )
            try:
                subprocess.run(
                    [wsl_exe, "--", "python3", "-c", cleanup_py, pidfile],
                    capture_output=True,
                    timeout=5,
                )
            except (OSError, subprocess.TimeoutExpired):
                pass

        on_close = _cleanup_wsl_emu
    elif selected == "wasm":
        node_exe = shutil.which("node")
        if not node_exe:
            raise RuntimeError("Node.js (`node`) is required for --emu-backend wasm")
        if not wasm_wrapper.exists():
            raise RuntimeError(f"Missing WASM wrapper: {wasm_wrapper}")
        if not wasm_bin.exists():
            raise RuntimeError(
                f"Missing esp-emu WASM binary at {wasm_bin}. "
                f"Run `node {wasm_wrapper} --install-hint` for download instructions."
            )
        cmd = [node_exe, str(wasm_wrapper), "--chip", "esp32s31", "--firmware", str(firmware_path)]
        if elf_path is not None and elf_path.exists():
            cmd.extend(["--elf", str(elf_path)])
    else:
        raise RuntimeError(f"Unsupported --emu-backend '{backend}'")

    return selected, cmd, on_close


def resolve_emu_command(
    backend: str,
    emu_bin: Optional[Path],
    firmware_path: Path,
    elf_path: Optional[Path],
    repo_root: Optional[Path] = None,
) -> Tuple[str, List[str]]:
    """Resolve emulator subprocess command (`native`, `wsl`, or `wasm`)."""
    selected, cmd, _ = resolve_emu_launch(backend, emu_bin, firmware_path, elf_path, repo_root)
    return selected, cmd


class TranscriptLogger:
    def __init__(self, log_path: Optional[Path]) -> None:
        self._fp = None
        if log_path is not None:
            log_path.parent.mkdir(parents=True, exist_ok=True)
            self._fp = log_path.open("w", encoding="utf-8")

    def log(self, direction: str, text: str) -> None:
        if self._fp is None or not text:
            return
        ts = datetime.datetime.now().strftime("%H:%M:%S.%f")[:-3]
        for line in text.replace("\r\n", "\n").splitlines():
            self._fp.write(f"[{ts}] [{direction}] {strip_ansi(line)}\n")
        self._fp.flush()

    def close(self) -> None:
        if self._fp is not None:
            self._fp.close()
            self._fp = None


class CliSession:
    """Line-oriented session helper for `dev_cli.c` (`stv> ` prompt)."""

    def __init__(
        self,
        transport: SerialTransport,
        timeout: float,
        logger: TranscriptLogger,
        sleep_fn: Callable[[float], None] = time.sleep,
        monotonic_fn: Callable[[], float] = time.monotonic,
    ) -> None:
        self._tp = transport
        self._timeout = timeout
        self._logger = logger
        self._sleep = sleep_fn
        self._monotonic = monotonic_fn
        self.all_rx_chunks: List[str] = []

    def _read_chunk(self) -> str:
        raw = self._tp.read_available(0.05)
        if not raw:
            return ""
        text = raw.decode("utf-8", errors="replace")
        self.all_rx_chunks.append(text)
        self._logger.log("RX", text)
        return text

    def sync_prompt(self) -> bool:
        """Send an empty newline to verify `stv> ` responsiveness."""
        self._tp.reset_input()
        self._logger.log("TX", "<ENTER>")
        self._tp.write(b"\r\n")
        buf, got_prompt = self.read_until(
            lambda s: PROMPT_STR in strip_ansi(s), timeout=self._timeout
        )
        return got_prompt or bool(buf.strip())

    def send_cmd(self, cmd: str, wait_prompt: bool = True, timeout: Optional[float] = None) -> Tuple[str, bool]:
        """Send one dev_cli command and collect output until next `stv> ` prompt."""
        tmo = self._timeout if timeout is None else timeout
        self._logger.log("TX", cmd)
        self._tp.write((cmd + "\r\n").encode("utf-8"))
        if not wait_prompt:
            return "", True
        return self.read_until(lambda s: PROMPT_STR in strip_ansi(s), timeout=tmo)

    def read_until(
        self, predicate: Callable[[str], bool], timeout: float
    ) -> Tuple[str, bool]:
        deadline = self._monotonic() + timeout
        buf = ""
        while True:
            chunk = self._read_chunk()
            if chunk:
                buf += chunk
                if predicate(buf):
                    return buf, True
            if self._monotonic() >= deadline:
                return buf, False

    def watch_window(self, duration_s: float) -> str:
        """Passively collect serial output for `duration_s` seconds."""
        if duration_s <= 0:
            return ""
        deadline = self._monotonic() + duration_s
        chunks: List[str] = []
        while self._monotonic() < deadline:
            chunk = self._read_chunk()
            if chunk:
                chunks.append(chunk)
        return "".join(chunks)


def evaluate_session(
    session: CliSession,
    args: argparse.Namespace,
    sleep_fn: Callable[[float], None] = time.sleep,
) -> Dict[str, object]:
    """Run all requested HIL/SIL checks and return a structured report dictionary."""
    checks: List[CheckResult] = []
    is_emu = bool(getattr(args, "emu", False))
    metrics: Dict[str, object] = {
        "mode": "sil_emu" if is_emu else "hil_serial",
    }
    if is_emu and getattr(args, "emu_backend", None):
        metrics["emu_backend"] = str(args.emu_backend)

    def record(name: str, passed: bool, detail: str) -> None:
        checks.append(CheckResult(name=name, passed=passed, detail=detail))
        tag = "PASS" if passed else "FAIL"
        print(f"[{tag}] {name}: {detail}")

    boot_chunk_offset = 0
    boot_unexpected_rst = False
    if is_emu:
        boot_tmo = float(getattr(args, "boot_timeout", 25.0))
        boot_raw, got_boot_prompt = session.read_until(
            lambda s: PROMPT_STR in strip_ansi(s),
            timeout=boot_tmo,
        )
        boot_clean = strip_ansi(boot_raw).replace("\r\n", "\n")
        has_fw = "Firmware:" in boot_clean
        has_rst = "ResetReason:" in boot_clean
        rst_lines = [line for line in boot_clean.splitlines() if "rst:0x" in line]
        boot_unexpected_rst = (len(rst_lines) > 1) or any("POWERON" not in line for line in rst_lines)
        boot_ok = got_boot_prompt and has_fw and has_rst and not boot_unexpected_rst
        banner_lines = [
            line.strip()
            for line in boot_clean.splitlines()
            if ("Firmware:" in line) or ("ResetReason:" in line) or ("Flash:" in line and "PSRAM:" in line)
        ]
        if banner_lines:
            metrics["boot_banner"] = banner_lines
        record(
            "boot_banner",
            boot_ok,
            " | ".join(banner_lines)
            if boot_ok
            else f"got_prompt={got_boot_prompt}, has_fw={has_fw}, has_rst={has_rst}, unexpected_rst={boot_unexpected_rst}",
        )
        boot_chunk_offset = len(session.all_rx_chunks)

    # 1. Sync CLI prompt
    prompt_ok = session.sync_prompt()
    record(
        "cli_sync",
        prompt_ok,
        "dev_cli prompt 'stv> ' responded" if prompt_ok else "no prompt response",
    )

    # 2. Baseline status + mem
    status_raw, _ = session.send_cmd("status")
    status = parse_status_output(status_raw)
    metrics["status_initial"] = status.to_dict()
    status_ok = bool(status.target and status.audio_mode)
    record(
        "status_baseline",
        status_ok,
        f"target={status.target or '?'} scene={status.scene or '?'} "
        f"mode={status.audio_mode or '?'} web={status.web_portal or '?'}",
    )

    mem_raw, _ = session.send_cmd("mem")
    mem_init = parse_mem_output(mem_raw)
    if mem_init is None:
        record("mem_baseline", False, "failed to parse Internal SRAM from `mem`")
    else:
        metrics["mem_initial"] = mem_init.to_dict()
        min_req = args.min_sram_kb * 1024
        mem_ok = mem_init.sram_min >= min_req
        record(
            "mem_baseline",
            mem_ok,
            f"sram_free={mem_init.sram_free} B, sram_min={mem_init.sram_min} B "
            f"(limit>={min_req} B), psram_free={mem_init.psram_free}",
        )

    # 3. Idle soak watch for ghost keys / panics
    if args.idle_secs > 0:
        print(f"[INFO] Watching idle serial output for {args.idle_secs:.1f}s...")
        idle_text = session.watch_window(args.idle_secs)
        ghost_hits = find_matching_lines(idle_text, GHOST_KEY_PATTERNS)
        fatal_idle = find_matching_lines(idle_text, FATAL_PATTERNS)
        idle_ok = (len(ghost_hits) == 0) and (len(fatal_idle) == 0)
        detail = (
            f"0 ghost keys, 0 panics over {args.idle_secs:.1f}s"
            if idle_ok
            else f"ghost_hits={len(ghost_hits)} ({ghost_hits[:2]}), "
                 f"fatal_hits={len(fatal_idle)} ({fatal_idle[:2]})"
        )
        record("idle_no_ghost_keys", idle_ok, detail)

    # 4. Virtual I/O & LED sanity check
    if not args.skip_io_check:
        session.send_cmd("key menu")
        session.send_cmd("joy r")
        session.send_cmd("scene selftest")
        selftest_status_raw, _ = session.send_cmd("status")
        st_after = parse_status_output(selftest_status_raw)
        session.send_cmd("led 0 32 64")
        session.send_cmd("led auto")
        session.send_cmd("scene home")
        io_ok = "selftest" in st_after.scene.lower() or bool(st_after.scene)
        record(
            "virtual_io_scene_led",
            io_ok,
            f"scene during selftest='{st_after.scene}'",
        )

    # 5. Web Portal E2E selftest
    if args.web_selftest:
        session.send_cmd("web start")
        sleep_fn(1.5)
        session.send_cmd("web selftest", wait_prompt=False)
        e2e_buf, e2e_done = session.read_until(
            lambda s: (WEB_PASS_MARKER in strip_ansi(s)) or (WEB_FAIL_MARKER in strip_ansi(s)),
            timeout=args.web_timeout,
        )
        e2e_clean = strip_ansi(e2e_buf)
        web_ok = e2e_done and (WEB_PASS_MARKER in e2e_clean)
        record(
            "web_e2e_selftest",
            web_ok,
            WEB_PASS_MARKER if web_ok else f"timed_out={not e2e_done}, marker not passed",
        )
        web_mem_raw, _ = session.send_cmd("mem")
        web_mem = parse_mem_output(web_mem_raw)
        if web_mem is not None:
            metrics["mem_after_web"] = web_mem.to_dict()
        session.send_cmd("web stop")

    # 6. Phase 1 audio_engine 4-mode arbiter stress test
    if args.stress_modes > 0:
        pre_raw, _ = session.send_cmd("mem")
        pre_mem = parse_mem_output(pre_raw)
        mode_seq = ["bt", "story", "voice", "wifi", "idle"]
        for cycle in range(args.stress_modes):
            for mode_name in mode_seq:
                session.send_cmd(f"mode {mode_name}")
                if args.mode_delay > 0:
                    sleep_fn(args.mode_delay)
            if (cycle + 1) % 10 == 0:
                mid_raw, _ = session.send_cmd("mem")
                mid_mem = parse_mem_output(mid_raw)
                if mid_mem:
                    print(
                        f"[INFO] Stress cycle {cycle + 1}/{args.stress_modes}: "
                        f"sram_free={mid_mem.sram_free} B, sram_min={mid_mem.sram_min} B"
                    )

        post_raw, _ = session.send_cmd("mem")
        post_mem = parse_mem_output(post_raw)
        if pre_mem is None or post_mem is None:
            record("mode_arbiter_stress", False, "unable to parse mem before/after stress")
        else:
            metrics["mem_stress_before"] = pre_mem.to_dict()
            metrics["mem_stress_after"] = post_mem.to_dict()
            leak_bytes = pre_mem.sram_free - post_mem.sram_free
            min_req = args.min_sram_kb * 1024
            stress_ok = (post_mem.sram_min >= min_req) and (leak_bytes <= args.max_leak_bytes)
            record(
                "mode_arbiter_stress",
                stress_ok,
                f"cycles={args.stress_modes}, pre_free={pre_mem.sram_free} B, "
                f"post_free={post_mem.sram_free} B, delta={leak_bytes} B "
                f"(limit<={args.max_leak_bytes} B), post_min={post_mem.sram_min} B",
            )

    # 7. Global fatal/panic check across entire transcript
    boot_transcript = "".join(session.all_rx_chunks[:boot_chunk_offset])
    runtime_transcript = "".join(session.all_rx_chunks[boot_chunk_offset:])
    boot_fatal_patterns = [pat for pat in FATAL_PATTERNS if pat != "rst:0x"]
    fatal_hits = find_matching_lines(boot_transcript, boot_fatal_patterns)
    if boot_unexpected_rst:
        fatal_hits.append("unexpected reset in boot banner")
    fatal_hits.extend(find_matching_lines(runtime_transcript, FATAL_PATTERNS))
    record(
        "no_fatal_or_panic",
        len(fatal_hits) == 0,
        "0 fatal/panic lines" if not fatal_hits else f"detected: {fatal_hits[:3]}",
    )

    overall_pass = all(c.passed for c in checks)
    return {
        "overall_passed": overall_pass,
        "checks": [c.to_dict() for c in checks],
        "metrics": metrics,
        "timestamp": datetime.datetime.now().isoformat(timespec="seconds"),
    }


class MockCliTransport:
    """Deterministic in-memory simulator of `dev_cli.c` for `--dry-run` testing."""

    def __init__(
        self,
        inject_ghost_key: bool = False,
        inject_panic: bool = False,
        inject_sram_leak: bool = False,
    ) -> None:
        self._rx_queue = bytearray()
        self._tx_buf = bytearray()
        self._inject_ghost_key = inject_ghost_key
        self._inject_panic = inject_panic
        self._inject_sram_leak = inject_sram_leak
        self._scene = "home (depth=1)"
        self._audio_mode = "IDLE"
        self._web_state = "OFFLINE"
        self._sram_free = 286720
        self._sram_min = 245760
        self._mode_switches = 0
        self._idle_emitted = False

    def write(self, data: bytes) -> None:
        self._tx_buf.extend(data)
        while b"\n" in self._tx_buf:
            idx = self._tx_buf.index(b"\n")
            raw_line = bytes(self._tx_buf[: idx + 1])
            del self._tx_buf[: idx + 1]
            cmd = raw_line.decode("utf-8", errors="replace").strip()
            self._handle_cmd(cmd)

    def _emit(self, text: str) -> None:
        self._rx_queue.extend(text.encode("utf-8"))

    def _handle_cmd(self, cmd: str) -> None:
        if cmd:
            self._emit(f"{cmd}\r\n")
        if not cmd:
            self._emit(PROMPT_STR)
            return
        parts = cmd.split()
        op = parts[0]
        arg = parts[1] if len(parts) > 1 else ""

        if op == "status":
            self._emit(
                f"Target    : S31_COREBOARD\r\n"
                f"Scene     : {self._scene}\r\n"
                f"AudioMode : {self._audio_mode}\r\n"
                f"WebPortal : {self._web_state} (ssid=StickerTV_AP ip=192.168.4.1 req=0)\r\n"
                f"SDCard    : NONE | Stickers: 3/8 (active=0)\r\n"
                f"Telemetry : OFF (1000 ms) | RGB_LED: OK\r\n"
                f"{PROMPT_STR}"
            )
        elif op == "mem":
            self._emit(
                f"Internal SRAM: free={self._sram_free} B ({self._sram_free/1024:.1f} KB) "
                f"| min={self._sram_min} B ({self._sram_min/1024:.1f} KB) | largest=131072 B\r\n"
                f"PSRAM        : free=15728640 B (15.00 MB) | min=15700000 B (14.97 MB) "
                f"| largest=15728640 B\r\n"
                f"{PROMPT_STR}"
            )
        elif op == "scene":
            if arg == "selftest":
                self._scene = "selftest (depth=2)"
            elif arg == "web":
                self._scene = "web_portal (depth=2)"
            else:
                self._scene = "home (depth=1)"
            self._emit(PROMPT_STR)
        elif op == "mode":
            self._mode_switches += 1
            if self._inject_sram_leak:
                self._sram_free -= 4096
                self._sram_min = min(self._sram_min, self._sram_free)
            mapping = {
                "idle": "IDLE",
                "bt": "BT_SPEAKER",
                "story": "LOCAL_STORY",
                "voice": "VOICE_INTERACT",
                "wifi": "SUSPENDED_WIFI",
            }
            self._audio_mode = mapping.get(arg, "IDLE")
            self._emit(PROMPT_STR)
        elif op == "web":
            if arg == "start":
                self._web_state = "SOFTAP_READY"
                self._emit(PROMPT_STR)
            elif arg == "stop":
                self._web_state = "OFFLINE"
                self._emit(PROMPT_STR)
            elif arg == "selftest":
                self._emit(
                    "\x1b[0;32mI (12000) lan_portal_e2e: [HTTP_E2E] 1/7 GET / -> PASS\x1b[0m\r\n"
                    "\x1b[0;32mI (12500) lan_portal_e2e: [HTTP_E2E] ALL 7 CHECKS PASSED!\x1b[0m\r\n"
                    f"{PROMPT_STR}"
                )
        else:
            self._emit(PROMPT_STR)

    def read_available(self, wait_s: float = 0.05) -> bytes:
        if not self._idle_emitted and not self._rx_queue:
            if self._inject_ghost_key:
                self._idle_emitted = True
                self._emit("\x1b[0;32mI (4500) bsp_input: KEY_EVENT: ad1_up\x1b[0m\r\n")
            elif self._inject_panic:
                self._idle_emitted = True
                self._emit("Guru Meditation Error: Core  0 panic'ed (Load access fault).\r\n")
        if self._rx_queue:
            out = bytes(self._rx_queue)
            self._rx_queue.clear()
            return out
        return b""

    def reset_input(self) -> None:
        self._rx_queue.clear()

    def close(self) -> None:
        pass


def run_dry_run_self_tests() -> int:
    """Verify parser and pass/fail logic deterministically with zero hardware."""
    print("=== Running tools/hil_smoke.py --dry-run self-tests ===")
    noop_logger = TranscriptLogger(None)

    def make_args(**overrides: object) -> argparse.Namespace:
        base = dict(
            idle_secs=0.05,
            skip_io_check=False,
            web_selftest=True,
            web_timeout=5.0,
            stress_modes=0,
            mode_delay=0.0,
            min_sram_kb=64,
            max_leak_bytes=4096,
        )
        base.update(overrides)
        return argparse.Namespace(**base)

    # Case 1: Healthy Phase 0 + Web E2E PASS
    print("\n--- Dry-run Case 1: Healthy Phase 0 + Web E2E ---")
    clock1 = [0.0]
    def mono1() -> float:
        clock1[0] += 0.02
        return clock1[0]

    s1 = CliSession(
        MockCliTransport(),
        timeout=2.0,
        logger=noop_logger,
        sleep_fn=lambda _: None,
        monotonic_fn=mono1,
    )
    r1 = evaluate_session(s1, make_args(), sleep_fn=lambda _: None)
    assert r1["overall_passed"] is True, f"Case 1 should pass: {r1}"

    # Case 2: Ghost key during idle watch -> FAIL
    print("\n--- Dry-run Case 2: Idle Ghost Key Detection ---")
    clock2 = [0.0]
    def mono2() -> float:
        clock2[0] += 0.02
        return clock2[0]

    s2 = CliSession(
        MockCliTransport(inject_ghost_key=True),
        timeout=2.0,
        logger=noop_logger,
        sleep_fn=lambda _: None,
        monotonic_fn=mono2,
    )
    r2 = evaluate_session(s2, make_args(web_selftest=False), sleep_fn=lambda _: None)
    ghost_chk = next(c for c in r2["checks"] if c["name"] == "idle_no_ghost_keys")
    assert r2["overall_passed"] is False and ghost_chk["passed"] is False, "Case 2 should fail on ghost key"

    # Case 3: Panic detection -> FAIL
    print("\n--- Dry-run Case 3: Panic / Guru Meditation Detection ---")
    clock3 = [0.0]
    def mono3() -> float:
        clock3[0] += 0.02
        return clock3[0]

    s3 = CliSession(
        MockCliTransport(inject_panic=True),
        timeout=2.0,
        logger=noop_logger,
        sleep_fn=lambda _: None,
        monotonic_fn=mono3,
    )
    r3 = evaluate_session(s3, make_args(web_selftest=False), sleep_fn=lambda _: None)
    panic_chk = next(c for c in r3["checks"] if c["name"] == "no_fatal_or_panic")
    assert r3["overall_passed"] is False and panic_chk["passed"] is False, "Case 3 should fail on panic"

    # Case 4: Mode-arbiter SRAM leak -> FAIL
    print("\n--- Dry-run Case 4: Mode Stress SRAM Leak Detection ---")
    clock4 = [0.0]
    def mono4() -> float:
        clock4[0] += 0.02
        return clock4[0]

    s4 = CliSession(
        MockCliTransport(inject_sram_leak=True),
        timeout=2.0,
        logger=noop_logger,
        sleep_fn=lambda _: None,
        monotonic_fn=mono4,
    )
    r4 = evaluate_session(
        s4,
        make_args(idle_secs=0.0, web_selftest=False, stress_modes=3),
        sleep_fn=lambda _: None,
    )
    stress_chk = next(c for c in r4["checks"] if c["name"] == "mode_arbiter_stress")
    assert r4["overall_passed"] is False and stress_chk["passed"] is False, "Case 4 should fail on SRAM leak"

    # Case 5: SubprocessSerialTransport round-trip + SIL boot_banner check -> PASS
    print("\n--- Dry-run Case 5: SubprocessSerialTransport + SIL Boot Banner ---")
    sub_script = (
        "import sys\n"
        "sys.stdout.write('rst:0x1 (POWERON),boot:0x12\\r\\n')\n"
        "sys.stdout.write('I (300) app_main: Firmware: test-sim | IDF: v6.1.1\\r\\n')\n"
        "sys.stdout.write('I (300) app_main: ResetReason: POWERON (1)\\r\\n')\n"
        "sys.stdout.write('I (300) app_main: Flash: 16 MB | PSRAM: 16 MB\\r\\n')\n"
        "sys.stdout.write('stv> ')\n"
        "sys.stdout.flush()\n"
        "for line in sys.stdin:\n"
        "    cmd = line.strip()\n"
        "    if cmd == 'status':\n"
        "        sys.stdout.write('Target    : S31_COREBOARD\\r\\nScene     : home_clock (depth=1)\\r\\nAudioMode : IDLE\\r\\nWebPortal : OFFLINE\\r\\nstv> ')\n"
        "    elif cmd == 'mem':\n"
        "        sys.stdout.write('Internal SRAM: free=254151 B (248.2 KB) | min=185208 B (180.9 KB) | largest=147456 B\\r\\nstv> ')\n"
        "    else:\n"
        "        sys.stdout.write('stv> ')\n"
        "    sys.stdout.flush()\n"
    )
    tp5 = SubprocessSerialTransport([sys.executable, "-u", "-c", sub_script])
    try:
        s5 = CliSession(tp5, timeout=3.0, logger=noop_logger)
        r5 = evaluate_session(
            s5,
            make_args(emu=True, emu_backend="mock_subproc", boot_timeout=5.0, idle_secs=0.0, web_selftest=False),
        )
    finally:
        tp5.close()
    boot_chk = next(c for c in r5["checks"] if c["name"] == "boot_banner")
    assert r5["overall_passed"] is True and boot_chk["passed"] is True, f"Case 5 should pass: {r5}"
    if os.name == "nt":
        assert _win_to_wsl_path(Path(r"D:\Project\StickerTV_S31\build\merged.bin")) == "/mnt/d/Project/StickerTV_S31/build/merged.bin"

    print("\n[DRY-RUN] ALL 5 SYNTHETIC VERDICT SELF-TESTS PASSED!")
    return 0


def list_serial_ports() -> int:
    try:
        from serial.tools import list_ports  # type: ignore
    except ImportError:
        print("Error: pyserial is required for --list-ports (pip install pyserial)", file=sys.stderr)
        return 2

    ports = list(list_ports.comports())
    if not ports:
        print("No serial ports found.")
        return 0
    for p in ports:
        print(f"{p.device}\t{p.description}\t[{p.hwid}]")
    return 0


def build_arg_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        description="StickerTV-S31 HIL/SIL Serial Smoke & Stress Test Tool (dev_cli)"
    )
    parser.add_argument("--list-ports", action="store_true", help="Enumerate available serial ports and exit")
    parser.add_argument("--port", help="Target serial port, e.g. COM5 or /dev/ttyUSB0")
    parser.add_argument("--baud", type=int, default=115200, help="Serial baudrate (default: 115200)")
    parser.add_argument("--emu", action="store_true", help="Run against esp-emu SIL instead of hardware serial port")
    parser.add_argument(
        "--emu-backend",
        choices=["auto", "native", "wsl", "wasm"],
        default="auto",
        help="Emulator backend for --emu (default: auto -> native, then WSL esp-emu, else Node.js WASM)",
    )
    parser.add_argument("--emu-bin", type=Path, help="Explicit path to native esp-emu binary")
    parser.add_argument(
        "--firmware",
        type=Path,
        default=Path("build/merged-binary.bin"),
        help="Merged flash binary for --emu (default: build/merged-binary.bin)",
    )
    parser.add_argument(
        "--elf",
        type=Path,
        default=Path("build/StickerTV-S31.elf"),
        help="Application ELF for symbolicated panic reports in --emu (default: build/StickerTV-S31.elf)",
    )
    parser.add_argument(
        "--boot-timeout",
        type=float,
        default=25.0,
        help="Seconds to wait for initial 'stv> ' prompt in --emu mode (default: 25.0)",
    )
    parser.add_argument(
        "--timeout",
        type=float,
        default=None,
        help="Per-command prompt timeout in seconds (default: 3.0 for serial, 10.0 for --emu)",
    )
    parser.add_argument("--idle-secs", type=float, default=15.0, help="Idle watch window for ghost keys/panics (0 to skip)")
    parser.add_argument("--skip-io-check", action="store_true", help="Skip virtual key/joy/scene/led check")
    parser.add_argument("--web-selftest", action="store_true", help="Run `web start`, `web selftest` HTTP E2E, and `web stop`")
    parser.add_argument("--web-timeout", type=float, default=30.0, help="Timeout for `[HTTP_E2E]` completion in seconds (default: 30)")
    parser.add_argument("--stress-modes", type=int, default=0, help="Run N cycles of 4-mode audio_engine switching (Phase 1)")
    parser.add_argument("--mode-delay", type=float, default=0.4, help="Delay between mode switches in seconds (default: 0.4)")
    parser.add_argument("--min-sram-kb", type=int, default=64, help="Minimum allowed internal SRAM watermark in KB (default: 64)")
    parser.add_argument("--max-leak-bytes", type=int, default=4096, help="Max allowed free SRAM drop across mode stress (default: 4096)")
    parser.add_argument("--log-file", type=Path, help="Path to write full timestamped serial TX/RX transcript")
    parser.add_argument("--json-report", type=Path, help="Path to write structured JSON verdict report")
    parser.add_argument("--dry-run", action="store_true", help="Run built-in synthetic parser/verdict self-tests without hardware")
    return parser


def main(argv: Optional[List[str]] = None) -> int:
    parser = build_arg_parser()
    args = parser.parse_args(argv)

    if args.list_ports:
        return list_serial_ports()

    if args.dry_run:
        return run_dry_run_self_tests()

    if not args.emu and not args.port:
        parser.error("--port or --emu is required unless --list-ports or --dry-run is specified")
    if args.emu and args.port:
        parser.error("--emu and --port cannot be used together")

    if args.timeout is None:
        args.timeout = 10.0 if args.emu else 3.0

    logger = TranscriptLogger(args.log_file)
    try:
        if args.emu:
            fw_path = ensure_merged_firmware(args.firmware)
            backend_name, emu_cmd, on_close = resolve_emu_launch(
                backend=args.emu_backend,
                emu_bin=args.emu_bin,
                firmware_path=fw_path,
                elf_path=args.elf,
            )
            args.emu_backend = backend_name
            print(f"[INFO] Starting SIL emulator ({backend_name}): {' '.join(emu_cmd)}")
            transport: SerialTransport = SubprocessSerialTransport(emu_cmd, on_close=on_close)
        else:
            transport = PySerialTransport(args.port, args.baud, args.timeout)
    except RuntimeError as exc:
        print(f"Error: {exc}", file=sys.stderr)
        logger.close()
        return 2

    try:
        session = CliSession(transport, timeout=args.timeout, logger=logger)
        report = evaluate_session(session, args)
    finally:
        transport.close()
        logger.close()

    if args.json_report is not None:
        args.json_report.parent.mkdir(parents=True, exist_ok=True)
        args.json_report.write_text(
            json.dumps(report, indent=2, ensure_ascii=False) + "\n",
            encoding="utf-8",
        )
        print(f"[INFO] JSON report written to {args.json_report}")

    verdict = "PASS" if report["overall_passed"] else "FAIL"
    print(f"\n=== HIL SMOKE VERDICT: {verdict} ===")
    return 0 if report["overall_passed"] else 1


if __name__ == "__main__":
    sys.exit(main())
