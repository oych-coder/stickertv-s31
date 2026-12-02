#!/usr/bin/env python3
"""
Pack TakWolf Ark Pixel (12px & 16px proportional BDF) + GNU Unifont 16px BDF
into compact 1-bit STVF binary files.

Strategy (Option A):
  - 12px: Ark Pixel 12px proportional zh_cn primary (3,748+ glyphs), missing GB2312
          Level-1 Hanzi (e.g. '恐') downscaled from Unifont 16x16 to 12x12.
  - 16px: Ark Pixel 16px proportional zh_cn primary for crisp ASCII & Pinyin tones,
          all missing CJK Hanzi/punctuation filled from GNU Unifont 15.1.05 16px BDF
          with baseline alignment.

Outputs:
  - Full SD card fonts: sdcard/system/font_12.bin, sdcard/system/font_16.bin
  - Minimal Flash fallback fonts: components/ui_engine/assets/fallback_font_12.bin, fallback_font_16.bin
"""

import gzip
import struct
import urllib.request
import zipfile
from pathlib import Path
from PIL import Image

ROOT = Path(__file__).resolve().parent.parent
CACHE_DIR = ROOT / "tools" / "cache"
SD_SYS_DIR = ROOT / "sdcard" / "system"
UI_ASSETS_DIR = ROOT / "components" / "ui_engine" / "assets"

ARK_VERSION = "2026.09.01"
FONT_ZIPS = {
    12: f"https://github.com/TakWolf/ark-pixel-font/releases/download/{ARK_VERSION}/ark-pixel-font-12px-proportional-bdf-v{ARK_VERSION}.zip",
    16: f"https://github.com/TakWolf/ark-pixel-font/releases/download/{ARK_VERSION}/ark-pixel-font-16px-proportional-bdf-v{ARK_VERSION}.zip",
}
UNIFONT_URL = "https://unifoundry.com/pub/unifont/unifont-15.1.05/font-builds/unifont-15.1.05.bdf.gz"

STVF_MAGIC = b"STVF"
STVF_VERSION = 1

PINYIN_TONES = (
    "āáǎàēéěèīíǐìōóǒòūúǔùǖǘǚǜü"
    "ĀÁǍÀĒÉĚÈĪÍǏÌŌÓǑÒŪÚǓÙǕǗǙǛÜ"
    "ɡ"
)

PUNCT_CHARS = "，。！？：；、“”‘’（）【】《》、·—…"

FALLBACK_HANZI = (
    "贴纸电视小波火箭猫星星恐龙工程自检模式长按返回无卡兜底"
    "绿色的草地时钟音量电量今日暗号已解锁待收集确定菜单"
    "切换彩条内存空间状态正常失败加载完成版本"
    "家长工作台连接中退出离线热点配网就绪"
)


def download_cached(url: str) -> Path:
    CACHE_DIR.mkdir(parents=True, exist_ok=True)
    dst = CACHE_DIR / url.split("/")[-1]
    if dst.exists() and dst.stat().st_size > 10000:
        return dst
    print(f"Downloading {url} ...")
    req = urllib.request.Request(url, headers={"User-Agent": "StickerTV-S3"})
    with urllib.request.urlopen(req, timeout=60) as resp, open(dst, "wb") as f:
        f.write(resp.read())
    print(f"Saved {dst} ({dst.stat().st_size} bytes)")
    return dst


def find_zh_cn_bdf(zf: zipfile.ZipFile) -> str:
    names = [n for n in zf.namelist() if n.lower().endswith(".bdf")]
    for pat in ("zh_cn", "zh-hans", "zh_hans", "zh-cn"):
        for n in names:
            if pat in n.lower():
                return n
    raise RuntimeError(f"Could not find Simplified Chinese BDF inside zip: {names}")


def build_full_charset() -> set[int]:
    cps = set(range(0x20, 0x7F))
    for ch in PINYIN_TONES + PUNCT_CHARS + FALLBACK_HANZI:
        cps.add(ord(ch))
    for lead in range(0xB0, 0xD8):
        for trail in range(0xA1, 0xFF):
            if lead == 0xD7 and trail >= 0xFA:
                continue
            try:
                ch = bytes([lead, trail]).decode("gb2312")
                cps.add(ord(ch))
            except UnicodeDecodeError:
                pass
    return cps


def build_fallback_charset() -> set[int]:
    cps = set(range(0x20, 0x7F))
    for ch in PINYIN_TONES + PUNCT_CHARS + FALLBACK_HANZI:
        cps.add(ord(ch))
    return cps


def parse_bdf_stream(stream, target_cps: set[int]):
    ascent = 12
    descent = 2
    pixel_size = 16
    glyphs = {}

    in_char = False
    in_bitmap = False
    encoding = -1
    dwidth_x = 0
    bbx = (0, 0, 0, 0)
    bitmap_rows = []

    for raw_line in stream:
        line = raw_line.decode("ascii", errors="ignore").strip()
        if not line:
            continue
        if line.startswith("PIXEL_SIZE "):
            pixel_size = int(line.split()[1])
        elif line.startswith("FONT_ASCENT "):
            ascent = int(line.split()[1])
        elif line.startswith("FONT_DESCENT "):
            descent = int(line.split()[1])
        elif line.startswith("STARTCHAR"):
            in_char = True
            in_bitmap = False
            encoding = -1
            dwidth_x = pixel_size
            bbx = (pixel_size, pixel_size, 0, -descent)
            bitmap_rows = []
        elif in_char:
            if line.startswith("ENCODING "):
                encoding = int(line.split()[1])
            elif line.startswith("DWIDTH "):
                dwidth_x = int(line.split()[1])
            elif line.startswith("BBX "):
                parts = line.split()
                bbx = (int(parts[1]), int(parts[2]), int(parts[3]), int(parts[4]))
            elif line == "BITMAP":
                if encoding in target_cps:
                    in_bitmap = True
                else:
                    in_char = False
            elif line == "ENDCHAR":
                if in_bitmap and encoding in target_cps:
                    w, h, bx, by = bbx
                    stride = (w + 7) // 8
                    buf = bytearray()
                    for row_hex in bitmap_rows[:h]:
                        row_bytes = bytes.fromhex(row_hex)
                        if len(row_bytes) < stride:
                            row_bytes = row_bytes + b"\x00" * (stride - len(row_bytes))
                        buf.extend(row_bytes[:stride])
                    while len(buf) < stride * h:
                        buf.extend(b"\x00" * stride)
                    glyphs[encoding] = {
                        "cp": encoding,
                        "w": w,
                        "h": h,
                        "x": bx,
                        "y": by,
                        "adv": max(1, min(255, dwidth_x)),
                        "stride": stride,
                        "data": bytes(buf),
                    }
                in_char = False
                in_bitmap = False
            elif in_bitmap:
                bitmap_rows.append(line)

    return pixel_size, ascent, descent, glyphs


def downscale_glyph_1bit(g: dict, dst_size: int, dst_descent: int) -> dict:
    src_w, src_h, stride = g["w"], g["h"], g["stride"]
    im = Image.new("1", (src_w, src_h), 0)
    px = im.load()
    data = g["data"]
    for y in range(src_h):
        row = data[y * stride : (y + 1) * stride]
        for x in range(src_w):
            if row[x >> 3] & (0x80 >> (x & 7)):
                px[x, y] = 1
    resized = im.resize((dst_size, dst_size), Image.Resampling.NEAREST)
    rpx = resized.load()
    dst_stride = (dst_size + 7) // 8
    out = bytearray(dst_stride * dst_size)
    for y in range(dst_size):
        for x in range(dst_size):
            if rpx[x, y]:
                out[y * dst_stride + (x >> 3)] |= (0x80 >> (x & 7))
    return {
        "cp": g["cp"],
        "w": dst_size,
        "h": dst_size,
        "x": 0,
        "y": -dst_descent,
        "adv": dst_size,
        "stride": dst_stride,
        "data": bytes(out),
    }


def write_stvf(out_path: Path, pixel_size: int, ascent: int, descent: int, glyphs: dict):
    out_path.parent.mkdir(parents=True, exist_ok=True)
    sorted_cps = sorted(glyphs.keys())
    header = struct.pack("<4sHHhhI", STVF_MAGIC, STVF_VERSION, pixel_size, ascent, descent, len(sorted_cps))

    index_bytes = bytearray()
    bitmap_blob = bytearray()
    for cp in sorted_cps:
        g = glyphs[cp]
        offset = len(bitmap_blob)
        bitmap_blob.extend(g["data"])
        index_bytes.extend(
            struct.pack(
                "<IIBBbbBBH",
                cp,
                offset,
                g["w"],
                g["h"],
                g["x"],
                g["y"],
                g["adv"],
                g["stride"],
                0,
            )
        )

    with open(out_path, "wb") as f:
        f.write(header)
        f.write(index_bytes)
        f.write(bitmap_blob)

    print(f"Wrote {out_path} ({len(sorted_cps)} glyphs, {out_path.stat().st_size} bytes)")


def main():
    full_cps = build_full_charset()
    fallback_cps = build_fallback_charset()

    unifont_gz = download_cached(UNIFONT_URL)
    print(f"Parsing {unifont_gz.name} ...")
    with gzip.open(unifont_gz, "rb") as uf:
        _, uni_ascent, uni_descent, uni_glyphs = parse_bdf_stream(uf, full_cps)
    print(f"Unifont loaded {len(uni_glyphs)} glyphs (ascent={uni_ascent}, descent={uni_descent})")

    # 12px: Ark Pixel 12px primary + Unifont downscaled fill for the few missing Hanzi (e.g. '恐')
    zip12 = download_cached(FONT_ZIPS[12])
    with zipfile.ZipFile(zip12, "r") as zf:
        bdf12 = find_zh_cn_bdf(zf)
        print(f"Parsing {bdf12} ...")
        with zf.open(bdf12, "r") as f:
            ps12, asc12, desc12, g12 = parse_bdf_stream(f, full_cps)

    filled12 = 0
    for cp in full_cps:
        if cp not in g12 and cp in uni_glyphs:
            g12[cp] = downscale_glyph_1bit(uni_glyphs[cp], 12, desc12)
            filled12 += 1
    print(f"12px: Ark={len(g12)-filled12}, Unifont-filled={filled12}")

    write_stvf(SD_SYS_DIR / "font_12.bin", ps12, asc12, desc12, g12)
    write_stvf(UI_ASSETS_DIR / "fallback_font_12.bin", ps12, asc12, desc12,
               {cp: g12[cp] for cp in fallback_cps if cp in g12})

    # 16px: Ark Pixel 16px primary (ASCII + Pinyin tones) + Unifont 16px native CJK fill
    zip16 = download_cached(FONT_ZIPS[16])
    with zipfile.ZipFile(zip16, "r") as zf:
        bdf16 = find_zh_cn_bdf(zf)
        print(f"Parsing {bdf16} ...")
        with zf.open(bdf16, "r") as f:
            ps16, asc16, desc16, g16 = parse_bdf_stream(f, full_cps)

    filled16 = 0
    for cp in full_cps:
        if cp not in g16 and cp in uni_glyphs:
            ug = dict(uni_glyphs[cp])
            # Baseline alignment: draw_y = y + asc16 - h - bbx_y
            ug["y"] = ug["y"] + (asc16 - uni_ascent)
            g16[cp] = ug
            filled16 += 1
    print(f"16px: Ark={len(g16)-filled16}, Unifont-filled={filled16}")

    write_stvf(SD_SYS_DIR / "font_16.bin", ps16, asc16, desc16, g16)
    write_stvf(UI_ASSETS_DIR / "fallback_font_16.bin", ps16, asc16, desc16,
               {cp: g16[cp] for cp in fallback_cps if cp in g16})

    # Verify target test string has 0 missing glyphs in both sizes
    check_str = "贴纸电视小波火箭猫星星恐龙工程自检模式长按返回无卡兜底绿色的草地lǜ sè de cǎo dì"
    miss12 = [c for c in check_str if ord(c) not in g12]
    miss16 = [c for c in check_str if ord(c) not in g16]
    print(f"Verification missing -> 12px: {miss12}, 16px: {miss16}")
    assert not miss12 and not miss16


if __name__ == "__main__":
    main()
