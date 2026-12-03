#!/usr/bin/env node
/**
 * Headless Node.js CLI wrapper around espressif/esp-emulator (WASM build).
 *
 * Allows running unmodified ESP32-S31 (and other ESP32*) merged flash binaries
 * on Windows / Linux / macOS with zero native esp-emu installation, streaming
 * UART0 I/O over stdio for interactive shells or `tools/hil_smoke.py --emu`.
 */

import fs from "node:fs";
import path from "node:path";
import { performance } from "node:perf_hooks";
import { fileURLToPath, pathToFileURL } from "node:url";

const __filename = fileURLToPath(import.meta.url);
const __dirname = path.dirname(__filename);
const DEFAULT_WASM_DIR = path.resolve(__dirname, "cache", "esp-emu-wasm", "www", "pkg");

function printUsage() {
    const msg = [
        "Usage: node tools/esp_emu_wasm.mjs [options]",
        "",
        "Options:",
        "  --chip <CHIP>            Target chip (default: esp32s31)",
        "  --firmware <PATH>        Merged flash binary (required)",
        "  --elf <PATH>             Application ELF for symbolicated panic backtraces",
        "  --wasm-dir <PATH>        Directory containing esp_emu.js & esp_emu_bg.wasm",
        "  --sd <PATH>              Optional SD card raw image",
        "  --sd-opts <OPTS>         SD card options (e.g. \"\" for SDMMC, \"cs=3\" for SPI)",
        "  --psram-size <SIZE>      Optional PSRAM hint (WASM build auto-configures per chip)",
        "  --wifi-ssid <SSID>       Virtual Wi-Fi AP SSID (optional)",
        "  --wifi-password <PASS>   Virtual Wi-Fi AP password (optional)",
        "  --timeout <SECS>         Stop after N wall-clock seconds (exit 0 unless faulted)",
        "  --exit-on <STRING>       Exit 0 as soon as UART output contains STRING",
        "  --no-panic-intercept     Let firmware panic handler print & reboot instead of halting",
        "  --batch-size <N>         Instructions per batch (default: 50000)",
        "  --install-hint           Print WASM bundle download instructions and exit",
        "  -h, --help               Show this help",
    ].join("\n");
    process.stdout.write(msg + "\n");
}

function printInstallHint(wasmDir) {
    const cacheRoot = path.resolve(__dirname, "cache");
    const lines = [
        `esp-emu WASM assets not found in: ${wasmDir}`,
        "Download esp-emu-1.3.0-wasm.tar.gz from GitHub Releases and extract into tools/cache/esp-emu-wasm/:",
        "  PowerShell:",
        `    New-Item -ItemType Directory -Force -Path "${path.join(cacheRoot, "esp-emu-wasm")}" | Out-Null`,
        `    Invoke-WebRequest -Uri "https://github.com/espressif/esp-emulator/releases/download/v1.3.0/esp-emu-1.3.0-wasm.tar.gz" -OutFile "${path.join(cacheRoot, "esp-emu-1.3.0-wasm.tar.gz")}"`,
        `    tar -xzf "${path.join(cacheRoot, "esp-emu-1.3.0-wasm.tar.gz")}" -C "${path.join(cacheRoot, "esp-emu-wasm")}" --strip-components=1`,
    ];
    process.stderr.write(lines.join("\n") + "\n");
}

function parseArgs(argv) {
    const opts = {
        chip: "esp32s31",
        firmware: "",
        elf: "",
        wasmDir: DEFAULT_WASM_DIR,
        sd: "",
        sdOpts: "",
        psramSize: "",
        wifiSsid: "",
        wifiPassword: "",
        timeoutSecs: 0,
        exitOn: "",
        noPanicIntercept: false,
        batchSize: 50000,
        installHint: false,
        help: false,
    };

    const needVal = (i, flag) => {
        if (i + 1 >= argv.length) {
            throw new Error(`Missing value for ${flag}`);
        }
        return argv[i + 1];
    };

    for (let i = 0; i < argv.length; i++) {
        const a = argv[i];
        switch (a) {
            case "-h":
            case "--help":
                opts.help = true;
                break;
            case "--install-hint":
                opts.installHint = true;
                break;
            case "--chip":
                opts.chip = needVal(i++, a);
                break;
            case "--firmware":
                opts.firmware = needVal(i++, a);
                break;
            case "--elf":
                opts.elf = needVal(i++, a);
                break;
            case "--wasm-dir":
                opts.wasmDir = path.resolve(needVal(i++, a));
                break;
            case "--sd":
                opts.sd = needVal(i++, a);
                break;
            case "--sd-opts":
                opts.sdOpts = needVal(i++, a);
                break;
            case "--psram-size":
                opts.psramSize = needVal(i++, a);
                break;
            case "--wifi-ssid":
                opts.wifiSsid = needVal(i++, a);
                break;
            case "--wifi-password":
                opts.wifiPassword = needVal(i++, a);
                break;
            case "--timeout":
                opts.timeoutSecs = Number.parseFloat(needVal(i++, a));
                if (!Number.isFinite(opts.timeoutSecs) || opts.timeoutSecs < 0) {
                    throw new Error(`Invalid --timeout value`);
                }
                break;
            case "--exit-on":
                opts.exitOn = needVal(i++, a);
                break;
            case "--no-panic-intercept":
                opts.noPanicIntercept = true;
                break;
            case "--batch-size":
                opts.batchSize = Number.parseInt(needVal(i++, a), 10);
                if (!Number.isFinite(opts.batchSize) || opts.batchSize <= 0) {
                    throw new Error(`Invalid --batch-size value`);
                }
                break;
            default:
                throw new Error(`Unknown argument: ${a}`);
        }
    }
    return opts;
}

async function main() {
    let opts;
    try {
        opts = parseArgs(process.argv.slice(2));
    } catch (err) {
        process.stderr.write(`Error: ${err.message}\n`);
        printUsage();
        process.exit(2);
    }

    if (opts.help) {
        printUsage();
        process.exit(0);
    }

    if (opts.installHint) {
        printInstallHint(opts.wasmDir);
        process.exit(0);
    }

    if (!opts.firmware) {
        process.stderr.write("Error: --firmware <PATH> is required\n");
        printUsage();
        process.exit(2);
    }

    const jsPath = path.join(opts.wasmDir, "esp_emu.js");
    const wasmPath = path.join(opts.wasmDir, "esp_emu_bg.wasm");
    if (!fs.existsSync(jsPath) || !fs.existsSync(wasmPath)) {
        printInstallHint(opts.wasmDir);
        process.exit(2);
    }

    if (!fs.existsSync(opts.firmware)) {
        process.stderr.write(`Error: firmware file not found: ${opts.firmware}\n`);
        process.exit(2);
    }

    const { initSync, WasmEmulator } = await import(pathToFileURL(jsPath).href);
    const wasmBytes = fs.readFileSync(wasmPath);
    initSync({ module: wasmBytes });

    const emulator = new WasmEmulator(opts.chip);

    if (opts.psramSize) {
        process.stderr.write(`[esp_emu_wasm] Note: WASM build auto-configures PSRAM for ${opts.chip} (ignoring --psram-size ${opts.psramSize})\n`);
    }

    if (opts.wifiSsid) {
        emulator.set_wifi_config(opts.wifiSsid, opts.wifiPassword || "");
    }

    if (!emulator.has_default_rom()) {
        throw new Error(`No embedded default ROM for chip '${opts.chip}'`);
    }
    emulator.load_default_rom();

    if (opts.sd) {
        if (!fs.existsSync(opts.sd)) {
            throw new Error(`SD image not found: ${opts.sd}`);
        }
        const sdBytes = new Uint8Array(fs.readFileSync(opts.sd));
        emulator.sd_attach(sdBytes, opts.sdOpts || "");
    }

    emulator.set_boot_from_rom(true);

    const fwBytes = new Uint8Array(fs.readFileSync(opts.firmware));
    emulator.load_firmware(fwBytes);

    if (opts.noPanicIntercept) {
        emulator.set_panic_intercept(false);
    }
    if (opts.elf) {
        if (!fs.existsSync(opts.elf)) {
            throw new Error(`ELF file not found: ${opts.elf}`);
        }
        const elfBytes = new Uint8Array(fs.readFileSync(opts.elf));
        emulator.load_app_elf(elfBytes);
    }

    let stopping = false;
    let exitCode = 0;
    let timerHandle = null;
    let timeoutHandle = null;
    let tailBuf = "";
    const tailLimit = Math.max(4096, opts.exitOn.length * 4);

    const cleanupAndExit = (code) => {
        if (stopping) return;
        stopping = true;
        if (timerHandle) clearTimeout(timerHandle);
        if (timeoutHandle) clearTimeout(timeoutHandle);
        try {
            process.stdin.pause();
        } catch {
            // ignore
        }
        try {
            emulator.free();
        } catch {
            // ignore
        }
        process.exit(code);
    };

    process.on("SIGINT", () => cleanupAndExit(0));
    process.on("SIGTERM", () => cleanupAndExit(0));

    process.stdin.on("data", (chunk) => {
        if (stopping || !chunk || chunk.length === 0) return;
        emulator.uart_input(new Uint8Array(chunk));
    });
    process.stdin.resume();

    if (opts.timeoutSecs > 0) {
        timeoutHandle = setTimeout(() => {
            process.stderr.write(`\n[esp_emu_wasm] Timeout reached (${opts.timeoutSecs}s)\n`);
            cleanupAndExit(exitCode);
        }, Math.round(opts.timeoutSecs * 1000));
    }

    const writeStdoutSync = (text) => {
        const buf = Buffer.from(text, "utf8");
        let off = 0;
        while (off < buf.length) {
            try {
                const n = fs.writeSync(1, buf, off, buf.length - off);
                if (n <= 0) break;
                off += n;
            } catch (err) {
                if (err && (err.code === "EAGAIN" || err.code === "EWOULDBLOCK")) {
                    process.stdout.write(buf.subarray(off));
                    break;
                }
                throw err;
            }
        }
    };

    const emitUart = (text) => {
        if (!text) return false;
        writeStdoutSync(text);
        if (opts.exitOn) {
            tailBuf += text;
            if (tailBuf.length > tailLimit) {
                tailBuf = tailBuf.slice(-tailLimit);
            }
            if (tailBuf.includes(opts.exitOn)) {
                return true;
            }
        }
        return false;
    };

    const tick = () => {
        if (stopping) return;
        const startMs = performance.now();
        let nextDelay = 0;

        while (!stopping) {
            const out = emulator.run_batch(opts.batchSize);
            if (emitUart(out)) {
                cleanupAndExit(0);
                return;
            }

            if (emulator.needs_restart()) {
                emulator.restart();
                if (emitUart("\r\n")) {
                    cleanupAndExit(0);
                    return;
                }
                break;
            }

            if (emulator.faulted()) {
                const report = emulator.fault_report();
                process.stderr.write(`\n[esp_emu_wasm] FAULTED:\n${report}\n`);
                exitCode = 1;
                cleanupAndExit(1);
                return;
            }

            emulator.wifi_tx_drain();

            const drift = emulator.throttle_delay_ms(performance.now());
            if (drift > 0) {
                nextDelay = Math.min(drift, 10);
                break;
            }

            if (performance.now() - startMs > 12) {
                break;
            }
        }

        if (!stopping) {
            timerHandle = setTimeout(tick, nextDelay);
        }
    };

    tick();
}

main().catch((err) => {
    process.stderr.write(`[esp_emu_wasm] Fatal: ${err && err.stack ? err.stack : err}\n`);
    process.exit(1);
});
