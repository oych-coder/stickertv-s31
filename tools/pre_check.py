#!/usr/bin/env python3
"""
StickerTV-S31 Static Pre-Build Guardrail & Size Gate.

Enforces ESP32-S31 hardware/API redlines from AGENTS.md before build/commit,
and tracks Flash / Internal DIRAM growth against tools/size_baseline.json.
"""

from __future__ import annotations

import argparse
import dataclasses
import datetime
import json
import os
import re
import subprocess
import sys
from pathlib import Path
from typing import Dict, List, Optional, Tuple

REPO_ROOT = Path(__file__).resolve().parent.parent
DEFAULT_MAP_PATH = REPO_ROOT / "build" / "StickerTV-S31.map"
DEFAULT_BASELINE_PATH = REPO_ROOT / "tools" / "size_baseline.json"
DEFAULT_PARTITIONS_PATH = REPO_ROOT / "partitions.csv"

FORBIDDEN_FLASH_PINS = {26, 27, 28, 30, 31, 32}
NON_EXISTENT_S31_PINS = {29, 41}
UART0_DEBUG_PINS = {58, 59}
COREBOARD_GBE_PHY_PINS = set(range(5, 20))  # GPIO5~19 occupied by GbE PHY
STRAPPING_PINS = {36, 37, 60, 61}
COREBOARD_ALLOWED_STRAPPING = {
    ("BSP_PIN_RGB_LED", 60),
    ("BSP_PIN_KEY_BOOT", 61),
}
ADC1_VALID_PINS = set(range(42, 50))  # GPIO42~49

FLASH_16MB_BYTES = 0x1000000
DEFAULT_MAX_DIRAM_DELTA = 16384
DEFAULT_MAX_FLASH_DELTA = 65536

PIN_MACRO_RE = re.compile(r"^\s*#define\s+(BSP_PIN_\w+)\s+GPIO_NUM_(\d+)\b", re.MULTILINE)
NVS_KEY_RE = re.compile(r'\bnvs_(?:get|set|erase)_\w+\s*\(\s*[^,]+,\s*"([^"]+)"')
COMMENT_RE = re.compile(r"//.*?$|/\*.*?\*/", re.DOTALL | re.MULTILINE)

DEPRECATED_PATTERNS: List[Tuple[str, re.Pattern[str]]] = [
    ("deprecated driver/i2c.h", re.compile(r'#\s*include\s*[<"]driver/i2c\.h[>"]')),
    ("deprecated driver/i2s.h", re.compile(r'#\s*include\s*[<"]driver/i2s\.h[>"]')),
    ("deprecated driver/adc.h", re.compile(r'#\s*include\s*[<"]driver/adc\.h[>"]')),
    ("deprecated adc_cali_raw_to_voltage()", re.compile(r"\badc_cali_raw_to_voltage\s*\(")),
    ("unsupported ADC_ATTEN_DB_12 on S31", re.compile(r"\bADC_ATTEN_DB_12\b")),
]
ES8388_FORBIDDEN_RE = re.compile(r'#\s*include\s*[<"]esp_codec_dev\.h[>"]')


def strip_c_comments(text: str) -> str:
    """Strip C/C++ line and block comments while preserving line count."""
    def _repl(match: re.Match[str]) -> str:
        s = match.group(0)
        return "\n" * s.count("\n")

    return COMMENT_RE.sub(_repl, text)


def check_pin_header_text(filename: str, raw_text: str) -> List[str]:
    """Validate BSP_PIN_* GPIO assignments for ESP32-S31 rules."""
    errors: List[str] = []
    clean = strip_c_comments(raw_text)
    is_coreboard = "coreboard" in filename.lower()

    for m in PIN_MACRO_RE.finditer(clean):
        macro = m.group(1)
        pin = int(m.group(2))

        if pin in FORBIDDEN_FLASH_PINS:
            errors.append(f"{filename}: {macro}=GPIO{pin} conflicts with QSPI Flash (26~28/30~32)")
        elif pin in NON_EXISTENT_S31_PINS:
            errors.append(f"{filename}: {macro}=GPIO{pin} does not physically exist on ESP32-S31")
        elif pin in UART0_DEBUG_PINS:
            errors.append(f"{filename}: {macro}=GPIO{pin} conflicts with UART0 debug port (58/59)")

        if is_coreboard and pin in COREBOARD_GBE_PHY_PINS:
            errors.append(f"{filename}: {macro}=GPIO{pin} conflicts with CoreBoard-1 GbE PHY (5~19)")

        if pin in STRAPPING_PINS:
            if not (is_coreboard and (macro, pin) in COREBOARD_ALLOWED_STRAPPING):
                errors.append(f"{filename}: {macro}=GPIO{pin} uses restricted Strapping pin")

        if macro.endswith("_ADC") or macro in {"BSP_PIN_JOY_HORZ", "BSP_PIN_JOY_VERT"}:
            if pin not in ADC1_VALID_PINS:
                errors.append(f"{filename}: {macro}=GPIO{pin} outside ADC1 range (42~49)")

    return errors


def check_source_text(rel_path: str, raw_text: str) -> List[str]:
    """Validate C/H source text for deprecated APIs and NVS key lengths."""
    errors: List[str] = []
    clean = strip_c_comments(raw_text)

    for desc, pat in DEPRECATED_PATTERNS:
        if pat.search(clean):
            errors.append(f"{rel_path}: forbidden {desc}")

    if "es8388" in rel_path.lower() and ES8388_FORBIDDEN_RE.search(clean):
        errors.append(f"{rel_path}: esp_codec_dev.h is forbidden for ES8388 driver")

    for m in NVS_KEY_RE.finditer(clean):
        key = m.group(1)
        if len(key) > 15:
            errors.append(f"{rel_path}: NVS key '{key}' length={len(key)} exceeds 15-char limit")

    return errors


def check_disp_drv_text(rel_path: str, raw_text: str) -> List[str]:
    """Ensure DMA ping-pong framebuffers stay 64-byte D-Cache aligned."""
    clean = strip_c_comments(raw_text)
    if "aligned(64)" not in clean:
        return [f"{rel_path}: missing aligned(64) 64B L1 D-Cache alignment attribute"]
    return []


def _parse_int(val: str) -> int:
    s = val.strip().lower()
    if s.endswith("k"):
        return int(s[:-1], 0) * 1024
    if s.endswith("m"):
        return int(s[:-1], 0) * 1024 * 1024
    return int(s, 0)


def check_partitions_text(raw_text: str, flash_limit: int = FLASH_16MB_BYTES) -> List[str]:
    """Check partitions.csv for overlaps, 16MB bounds, and coredump partition."""
    errors: List[str] = []
    regions: List[Tuple[str, int, int]] = []
    has_coredump = False

    for idx, line in enumerate(raw_text.splitlines(), start=1):
        stripped = line.strip()
        if not stripped or stripped.startswith("#"):
            continue
        cols = [c.strip() for c in stripped.split(",")]
        if len(cols) < 5:
            errors.append(f"partitions.csv:{idx}: malformed row '{stripped}'")
            continue
        name, ptype, subtype, off_s, size_s = cols[:5]
        try:
            offset = _parse_int(off_s)
            size = _parse_int(size_s)
        except ValueError:
            errors.append(f"partitions.csv:{idx}: invalid offset/size '{off_s}', '{size_s}'")
            continue

        if size <= 0:
            errors.append(f"partitions.csv:{idx}: partition '{name}' size <= 0")
            continue

        end = offset + size
        if end > flash_limit:
            errors.append(
                f"partitions.csv:{idx}: '{name}' end=0x{end:X} exceeds 16MB (0x{flash_limit:X})"
            )

        for prev_name, prev_off, prev_end in regions:
            if max(offset, prev_off) < min(end, prev_end):
                errors.append(
                    f"partitions.csv:{idx}: '{name}' [0x{offset:X},0x{end:X}) overlaps "
                    f"'{prev_name}' [0x{prev_off:X},0x{prev_end:X})"
                )
        regions.append((name, offset, end))

        if ptype == "data" and subtype == "coredump":
            has_coredump = True

    if not has_coredump:
        errors.append("partitions.csv: missing 'data, coredump' partition for crash forensics")

    return errors


def run_static_checks(repo_root: Path) -> Tuple[List[str], int]:
    """Execute all repository static checks and return (errors, files_scanned)."""
    errors: List[str] = []
    files_scanned = 0

    for pin_name in ("bsp_pins_s31_coreboard.h", "bsp_pins_s31_minitoo.h"):
        pin_path = repo_root / "components" / "bsp" / "include" / pin_name
        if not pin_path.is_file():
            errors.append(f"Missing expected BSP pin header: {pin_path}")
        else:
            files_scanned += 1
            errors.extend(check_pin_header_text(pin_name, pin_path.read_text(encoding="utf-8")))

    for root_dir in (repo_root / "main", repo_root / "components"):
        if not root_dir.is_dir():
            continue
        for src_path in sorted(root_dir.rglob("*")):
            if src_path.suffix not in {".c", ".h"} or not src_path.is_file():
                continue
            files_scanned += 1
            rel = src_path.relative_to(repo_root).as_posix()
            errors.extend(check_source_text(rel, src_path.read_text(encoding="utf-8")))

    disp_path = repo_root / "components" / "ui_engine" / "src" / "disp_drv.c"
    if not disp_path.is_file():
        errors.append(f"Missing display driver: {disp_path}")
    else:
        errors.extend(
            check_disp_drv_text(
                "components/ui_engine/src/disp_drv.c",
                disp_path.read_text(encoding="utf-8"),
            )
        )

    part_path = repo_root / "partitions.csv"
    if not part_path.is_file():
        errors.append(f"Missing partitions.csv: {part_path}")
    else:
        files_scanned += 1
        errors.extend(check_partitions_text(part_path.read_text(encoding="utf-8")))

    return errors, files_scanned


def find_idf_python() -> Optional[str]:
    """Locate a Python executable that has `esp_idf_size` installed."""
    try:
        import esp_idf_size  # type: ignore # noqa: F401
        return sys.executable
    except ImportError:
        pass

    candidates: List[Path] = []
    if env_py := os.environ.get("IDF_PYTHON_ENV_PATH"):
        candidates.append(Path(env_py) / "Scripts" / "python.exe")
        candidates.append(Path(env_py) / "bin" / "python")

    eim_json = Path(r"C:\Espressif\tools\eim_idf.json")
    if eim_json.is_file():
        try:
            data = json.loads(eim_json.read_text(encoding="utf-8"))
            for item in data.get("idfInstalled", []):
                if item.get("name") == "v6.1.1" and item.get("python"):
                    candidates.append(Path(item["python"]))
            for item in data.get("idfInstalled", []):
                if item.get("python"):
                    candidates.append(Path(item["python"]))
        except (OSError, json.JSONDecodeError):
            pass

    candidates.append(
        Path(r"D:\Project\DIY_Project\09_esp32\espressif\tools\python\v6.1.1\venv\Scripts\python.exe")
    )

    for cand in candidates:
        if cand.is_file():
            return str(cand)
    return None


@dataclasses.dataclass
class SizeMetrics:
    total_size: int
    flash_used: int
    diram_used: int
    diram_free: int
    diram_total: int

    def to_dict(self) -> Dict[str, int]:
        return dataclasses.asdict(self)


def read_map_size_metrics(map_path: Path) -> SizeMetrics:
    """Invoke `esp_idf_size --format json2` on the ELF map file."""
    if not map_path.is_file():
        raise RuntimeError(f"Map file not found: {map_path}. Build firmware first.")

    idf_py = find_idf_python()
    if idf_py is None:
        raise RuntimeError("Could not locate ESP-IDF Python venv with `esp_idf_size`.")

    proc = subprocess.run(
        [idf_py, "-m", "esp_idf_size", "--format", "json2", str(map_path)],
        capture_output=True,
        text=True,
        encoding="utf-8",
        errors="replace",
    )
    if proc.returncode != 0:
        raise RuntimeError(f"esp_idf_size failed (rc={proc.returncode}): {proc.stderr.strip()}")

    data = json.loads(proc.stdout)
    layout_map = {entry["name"]: entry for entry in data.get("layout", []) if "name" in entry}
    flash = layout_map.get("Flash", {})
    diram = layout_map.get("DIRAM", {})
    if not diram:
        raise RuntimeError(f"DIRAM entry missing in esp_idf_size json2 output: {list(layout_map)}")

    return SizeMetrics(
        total_size=int(data.get("total_size", 0)),
        flash_used=int(flash.get("used", 0)),
        diram_used=int(diram.get("used", 0)),
        diram_free=int(diram.get("free", 0)),
        diram_total=int(diram.get("total", 0)),
    )


def evaluate_size_against_baseline(
    metrics: SizeMetrics, baseline: Dict[str, object]
) -> Tuple[bool, str]:
    """Compare current Flash / DIRAM usage against baseline thresholds."""
    base_diram = int(baseline["diram_used"])
    base_total = int(baseline["total_size"])
    max_diram_delta = int(baseline.get("max_diram_delta_bytes", DEFAULT_MAX_DIRAM_DELTA))
    max_flash_delta = int(baseline.get("max_flash_delta_bytes", DEFAULT_MAX_FLASH_DELTA))

    diram_delta = metrics.diram_used - base_diram
    flash_delta = metrics.total_size - base_total

    ok = (diram_delta <= max_diram_delta) and (flash_delta <= max_flash_delta)
    detail = (
        f"DIRAM used={metrics.diram_used} B (delta={diram_delta:+d} B, limit<={max_diram_delta:+d} B, "
        f"free={metrics.diram_free} B) | "
        f"Total image={metrics.total_size} B (delta={flash_delta:+d} B, limit<={max_flash_delta:+d} B)"
    )
    return ok, detail


def run_self_test() -> int:
    """Deterministic unit tests covering positive and negative guardrail cases."""
    print("=== Running tools/pre_check.py --self-test ===")

    # 1. GPIO checks
    ok_cb = """
    /* Warning comment mentioning GPIO26 should be ignored */
    #define BSP_PIN_RGB_LED GPIO_NUM_60
    #define BSP_PIN_KEY_BOOT GPIO_NUM_61
    #define BSP_PIN_ADKEY_ADC GPIO_NUM_43
    """
    assert check_pin_header_text("bsp_pins_s31_coreboard.h", ok_cb) == [], "Valid CoreBoard pins failed"

    bad_cb = """
    #define BSP_PIN_BAD1 GPIO_NUM_26
    #define BSP_PIN_BAD2 GPIO_NUM_29
    #define BSP_PIN_BAD3 GPIO_NUM_12
    #define BSP_PIN_BAD4 GPIO_NUM_36
    #define BSP_PIN_BAD5_ADC GPIO_NUM_10
    """
    errs_cb = check_pin_header_text("bsp_pins_s31_coreboard.h", bad_cb)
    assert len(errs_cb) >= 5, f"Expected >=5 pin violations, got: {errs_cb}"

    # 2. Deprecated APIs + comment filtering + ES8388 rule
    ok_src = '// #include "driver/i2c.h"\n/* adc_cali_raw_to_voltage() */\n#include "driver/i2c_master.h"\n'
    assert check_source_text("components/bsp/src/bsp_board.c", ok_src) == []

    bad_src = '#include "driver/i2c.h"\nint x = ADC_ATTEN_DB_12;\nadc_cali_raw_to_voltage(h, 0, &mv);\n'
    assert len(check_source_text("components/bsp/src/bsp_input.c", bad_src)) == 3

    bad_es8388 = '#include "esp_codec_dev.h"\n'
    assert len(check_source_text("components/bsp/src/bsp_es8388.c", bad_es8388)) == 1

    # 3. NVS key length > 15
    assert check_source_text("main/a.c", 'nvs_set_u8(h, "ok_15_chars_key", 1);') == []
    assert len(check_source_text("main/a.c", 'nvs_set_u8(h, "too_long_16chars", 1);')) == 1

    # 4. 64B D-Cache alignment
    assert check_disp_drv_text("disp_drv.c", "DMA_ATTR __attribute__((aligned(64))) uint16_t fb;") == []
    assert len(check_disp_drv_text("disp_drv.c", "DMA_ATTR uint16_t fb;")) == 1

    # 5. Partition table check
    bad_part = "www, data, littlefs, 0xC20000, 0x400000,\n"
    part_errs = check_partitions_text(bad_part)
    assert len(part_errs) == 2, f"Expected overflow + missing coredump, got {part_errs}"

    # 6. Size gate check
    base = {
        "diram_used": 248000,
        "total_size": 1430000,
        "max_diram_delta_bytes": 16384,
        "max_flash_delta_bytes": 65536,
    }
    ok_sz, _ = evaluate_size_against_baseline(
        SizeMetrics(1432000, 1228000, 250000, 253744, 503744), base
    )
    assert ok_sz is True
    bad_sz, _ = evaluate_size_against_baseline(
        SizeMetrics(1432000, 1228000, 270000, 233744, 503744), base
    )
    assert bad_sz is False

    print("[SELF-TEST] ALL 6 STATIC & SIZE GUARDRAIL TESTS PASSED!")
    return 0


def build_arg_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        description="StickerTV-S31 static pre-build guardrail and Flash/DIRAM size gate"
    )
    parser.add_argument(
        "--check-size",
        action="store_true",
        help="Compare build/StickerTV-S31.map against tools/size_baseline.json",
    )
    parser.add_argument(
        "--update-baseline",
        action="store_true",
        help="Write current build/StickerTV-S31.map metrics to tools/size_baseline.json",
    )
    parser.add_argument(
        "--map-file",
        type=Path,
        default=DEFAULT_MAP_PATH,
        help=f"Path to ELF map file (default: {DEFAULT_MAP_PATH})",
    )
    parser.add_argument(
        "--baseline",
        type=Path,
        default=DEFAULT_BASELINE_PATH,
        help=f"Path to size baseline JSON (default: {DEFAULT_BASELINE_PATH})",
    )
    parser.add_argument(
        "--self-test",
        action="store_true",
        help="Run built-in synthetic guardrail unit tests and exit",
    )
    return parser


def main(argv: Optional[List[str]] = None) -> int:
    parser = build_arg_parser()
    args = parser.parse_args(argv)

    if args.self_test:
        return run_self_test()

    errors, scanned = run_static_checks(REPO_ROOT)
    if errors:
        print(f"[FAIL] Static pre-check found {len(errors)} violation(s) across {scanned} files:")
        for err in errors:
            print(f"  - {err}")
        return 1
    print(f"[PASS] Static pre-check: 0 violations across {scanned} files (GPIO, API, NVS, 64B Cache, Partitions)")

    if args.update_baseline:
        metrics = read_map_size_metrics(args.map_file)
        payload = {
            **metrics.to_dict(),
            "max_diram_delta_bytes": DEFAULT_MAX_DIRAM_DELTA,
            "max_flash_delta_bytes": DEFAULT_MAX_FLASH_DELTA,
            "updated_at": datetime.datetime.now().isoformat(timespec="seconds"),
        }
        args.baseline.parent.mkdir(parents=True, exist_ok=True)
        args.baseline.write_text(json.dumps(payload, indent=2) + "\n", encoding="utf-8")
        print(f"[PASS] Size baseline updated at {args.baseline}: {metrics.to_dict()}")
        return 0

    if args.check_size:
        if not args.baseline.is_file():
            print(f"[FAIL] Baseline file missing: {args.baseline}. Run with --update-baseline first.")
            return 1
        metrics = read_map_size_metrics(args.map_file)
        baseline = json.loads(args.baseline.read_text(encoding="utf-8"))
        ok, detail = evaluate_size_against_baseline(metrics, baseline)
        tag = "PASS" if ok else "FAIL"
        print(f"[{tag}] Size gate: {detail}")
        return 0 if ok else 1

    return 0


if __name__ == "__main__":
    sys.exit(main())
