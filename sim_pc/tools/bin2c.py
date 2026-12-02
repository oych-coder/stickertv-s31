#!/usr/bin/env python3
"""Convert a binary asset file into a C source exporting ESP-IDF EMBED_FILES symbols."""
import hashlib
import os
import sys


def main() -> int:
    if len(sys.argv) != 4:
        print(f"Usage: {sys.argv[0]} <input_bin> <output_c> <symbol_base>", file=sys.stderr)
        return 1

    in_path, out_path, sym = sys.argv[1], sys.argv[2], sys.argv[3]
    with open(in_path, "rb") as f:
        data = f.read()

    # Keep PE/COFF section base <= 5 chars so "<base>$1" / "<base>$2" stay within 8 chars
    tag = hashlib.md5(sym.encode("utf-8")).hexdigest()[:4]
    sec1 = f".s{tag}$1"
    sec2 = f".s{tag}$2"

    os.makedirs(os.path.dirname(os.path.abspath(out_path)), exist_ok=True)
    with open(out_path, "w", encoding="utf-8", newline="\n") as out:
        out.write("#include <stdint.h>\n\n")
        out.write("#ifdef _MSC_VER\n")
        out.write(f'#pragma section("{sec1}", read)\n')
        out.write(f'#pragma section("{sec2}", read)\n')
        out.write(f'__declspec(allocate("{sec1}")) const uint8_t _binary_{sym}_start[{len(data)}] = {{\n')
        out.write("#else\n")
        out.write(f'const uint8_t _binary_{sym}_start[{len(data)}] __attribute__((section(".rodata.{tag}.1"))) = {{\n')
        out.write("#endif\n")
        for i in range(0, len(data), 16):
            chunk = ", ".join(f"0x{b:02X}" for b in data[i : i + 16])
            out.write(f"    {chunk},\n")
        out.write("};\n\n")
        out.write("#ifdef _MSC_VER\n")
        out.write(f'__declspec(allocate("{sec2}")) const uint8_t _binary_{sym}_end[1] = {{ 0 }};\n')
        out.write("#else\n")
        out.write(f'const uint8_t _binary_{sym}_end[1] __attribute__((section(".rodata.{tag}.2"))) = {{ 0 }};\n')
        out.write("#endif\n")
    return 0


if __name__ == "__main__":
    sys.exit(main())
