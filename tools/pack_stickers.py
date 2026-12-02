#!/usr/bin/env python3
"""
Generate StickerTV-S3 animated RGB565 stickers (.stv) and SD card JSON manifests.

STVS binary layout (little-endian, 16-byte header):
  magic:    4s = b"STVS"
  version:  u16 = 1
  width:    u16
  height:   u16
  frames:   u16
  fps:      u16
  colorkey: u16 = 0xF81F
  pixels:   frames * width * height * uint16 (logical RGB565, little-endian)
"""

import json
import struct
from pathlib import Path
from PIL import Image, ImageDraw

ROOT = Path(__file__).resolve().parent.parent
SD_DIR = ROOT / "sdcard"
CORE_ASSETS_DIR = ROOT / "components" / "sticker_core" / "assets"

COLORKEY_RGB = (255, 0, 255)  # 0xF81F
COLORKEY_565 = 0xF81F


def rgb888_to_rgb565(r: int, g: int, b: int) -> int:
    if (r, g, b) == COLORKEY_RGB:
        return COLORKEY_565
    val = ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3)
    if val == COLORKEY_565:
        val ^= 0x0020
    return val


def image_to_rgb565_bytes(img: Image.Image) -> bytes:
    rgb = img.convert("RGB")
    w, h = rgb.size
    out = bytearray(w * h * 2)
    px = rgb.load()
    idx = 0
    for y in range(h):
        for x in range(w):
            r, g, b = px[x, y]
            val = rgb888_to_rgb565(r, g, b)
            struct.pack_into("<H", out, idx, val)
            idx += 2
    return bytes(out)


def write_stv(out_path: Path, frames: list[Image.Image], fps: int) -> None:
    out_path.parent.mkdir(parents=True, exist_ok=True)
    w, h = frames[0].size
    header = struct.pack("<4sHHHHHH", b"STVS", 1, w, h, len(frames), fps, COLORKEY_565)
    with open(out_path, "wb") as f:
        f.write(header)
        for im in frames:
            f.write(image_to_rgb565_bytes(im))
    print(f"Wrote {out_path} ({w}x{h}, {len(frames)} frames @ {fps}fps, {out_path.stat().st_size} bytes)")


def new_canvas(w: int, h: int) -> tuple[Image.Image, ImageDraw.ImageDraw]:
    im = Image.new("RGB", (w, h), COLORKEY_RGB)
    return im, ImageDraw.Draw(im)


def make_tv_buddy_frames(size: int = 48, count: int = 4) -> list[Image.Image]:
    frames = []
    for i in range(count):
        im, d = new_canvas(size, size)
        bob = [0, -2, 0, 1][i % 4]
        # Antennas + sparks
        d.line([(16, 4 + bob), (22, 12 + bob)], fill=(255, 168, 32), width=2)
        d.line([(32, 4 + bob), (26, 12 + bob)], fill=(255, 168, 32), width=2)
        spark_c = [(255, 240, 64), (64, 240, 255), (255, 100, 180), (255, 240, 64)][i % 4]
        d.rectangle([14, 2 + bob, 17, 5 + bob], fill=spark_c)
        d.rectangle([31, 2 + bob, 34, 5 + bob], fill=spark_c)

        # Rounded orange TV body
        d.rounded_rectangle([6, 11 + bob, 41, 41 + bob], radius=6, fill=(255, 148, 24), outline=(40, 24, 16), width=2)
        # Feet
        d.rectangle([12, 41 + bob, 17, 45 + bob], fill=(40, 24, 16))
        d.rectangle([30, 41 + bob, 35, 45 + bob], fill=(40, 24, 16))

        # Screen bezel & cyan CRT
        d.rounded_rectangle([10, 15 + bob, 32, 36 + bob], radius=3, fill=(24, 32, 48))
        d.rectangle([12, 17 + bob, 30, 34 + bob], fill=(64, 224, 248))

        # Face expression (blink on frame 2)
        if i == 2:
            d.line([(15, 23 + bob), (19, 23 + bob)], fill=(16, 24, 40), width=2)
            d.line([(23, 23 + bob), (27, 23 + bob)], fill=(16, 24, 40), width=2)
        else:
            d.rectangle([15, 21 + bob, 18, 25 + bob], fill=(16, 24, 40))
            d.rectangle([24, 21 + bob, 27, 25 + bob], fill=(16, 24, 40))
            d.point((16, 22 + bob), fill=(255, 255, 255))
            d.point((25, 22 + bob), fill=(255, 255, 255))

        # Smile
        d.arc([17, 25 + bob, 25, 31 + bob], start=10, end=170, fill=(16, 24, 40), width=2)

        # Side knobs
        d.rectangle([35, 18 + bob, 38, 21 + bob], fill=(255, 64, 64) if i % 2 == 0 else (255, 224, 64))
        d.rectangle([35, 24 + bob, 38, 27 + bob], fill=(80, 240, 120))
        d.line([(35, 31 + bob), (38, 31 + bob)], fill=(40, 24, 16), width=1)
        d.line([(35, 34 + bob), (38, 34 + bob)], fill=(40, 24, 16), width=1)
        frames.append(im)
    return frames


def make_rocket_cat_frames(size: int = 48, count: int = 4) -> list[Image.Image]:
    frames = []
    for i in range(count):
        im, d = new_canvas(size, size)
        dy = [0, -2, -1, 1][i % 4]

        # Exhaust flame
        flame_len = [8, 12, 10, 6][i % 4]
        d.polygon([(19, 36 + dy), (29, 36 + dy), (24, 36 + dy + flame_len)], fill=(255, 110, 20))
        d.polygon([(21, 36 + dy), (27, 36 + dy), (24, 36 + dy + max(3, flame_len - 4))], fill=(255, 240, 80))

        # Rocket fins
        d.polygon([(14, 28 + dy), (18, 24 + dy), (18, 36 + dy), (12, 36 + dy)], fill=(232, 64, 64))
        d.polygon([(34, 28 + dy), (30, 24 + dy), (30, 36 + dy), (36, 36 + dy)], fill=(232, 64, 64))

        # Rocket body
        d.rounded_rectangle([16, 10 + dy, 32, 36 + dy], radius=7, fill=(240, 244, 250), outline=(48, 56, 72), width=2)
        d.polygon([(17, 13 + dy), (24, 4 + dy), (31, 13 + dy)], fill=(232, 64, 64))

        # Cat window
        d.ellipse([18, 16 + dy, 30, 28 + dy], fill=(64, 192, 248), outline=(48, 56, 72), width=2)
        # Cat ears + head
        d.polygon([(20, 21 + dy), (21, 17 + dy), (23, 20 + dy)], fill=(255, 196, 80))
        d.polygon([(25, 20 + dy), (27, 17 + dy), (28, 21 + dy)], fill=(255, 196, 80))
        d.ellipse([20, 19 + dy, 28, 26 + dy], fill=(255, 196, 80))
        d.point((22, 22 + dy), fill=(32, 32, 32))
        d.point((26, 22 + dy), fill=(32, 32, 32))

        # Twinkle stars around rocket
        star_y = (8 + i * 9) % 38 + 4
        d.rectangle([6, star_y, 8, star_y + 2], fill=(255, 240, 120))
        d.rectangle([39, 44 - star_y, 41, 46 - star_y], fill=(160, 240, 255))
        frames.append(im)
    return frames


def make_star_dino_frames(size: int = 48, count: int = 4) -> list[Image.Image]:
    frames = []
    for i in range(count):
        im, d = new_canvas(size, size)
        hop = [0, -3, -2, 0][i % 4]

        # Tail
        d.polygon([(9, 32 + hop), (16, 28 + hop), (16, 36 + hop)], fill=(64, 192, 96))
        # Body & head
        d.rounded_rectangle([15, 22 + hop, 32, 38 + hop], radius=5, fill=(80, 216, 112), outline=(28, 84, 48), width=2)
        d.rounded_rectangle([21, 12 + hop, 37, 25 + hop], radius=4, fill=(80, 216, 112), outline=(28, 84, 48), width=2)
        # Belly
        d.rectangle([20, 27 + hop, 28, 36 + hop], fill=(208, 248, 160))
        # Eye & smile
        d.rectangle([29, 15 + hop, 31, 18 + hop], fill=(20, 32, 24))
        d.line([(32, 21 + hop), (35, 21 + hop)], fill=(28, 84, 48), width=1)
        # Back spikes
        for sy in (14, 20, 26):
            d.polygon([(14, sy + hop), (18, sy - 2 + hop), (18, sy + 2 + hop)], fill=(255, 192, 48))
        # Legs alternating
        if i % 2 == 0:
            d.rectangle([17, 38 + hop, 21, 43 + hop], fill=(64, 176, 88))
            d.rectangle([26, 37 + hop, 30, 41 + hop], fill=(64, 176, 88))
        else:
            d.rectangle([17, 37 + hop, 21, 41 + hop], fill=(64, 176, 88))
            d.rectangle([26, 38 + hop, 30, 43 + hop], fill=(64, 176, 88))

        # Floating golden star
        sx, sy = 10, 10 + (i % 2) * 2
        d.line([(sx - 3, sy), (sx + 3, sy)], fill=(255, 232, 64), width=1)
        d.line([(sx, sy - 3), (sx, sy + 3)], fill=(255, 232, 64), width=1)
        d.point((sx, sy), fill=(255, 255, 255))
        frames.append(im)
    return frames


def write_json(path: Path, data: dict) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    with open(path, "w", encoding="utf-8") as f:
        json.dump(data, f, ensure_ascii=False, indent=2)
    print(f"Wrote {path}")


def main():
    write_stv(SD_DIR / "stickers" / "tv_buddy.stv", make_tv_buddy_frames(48, 4), fps=6)
    write_stv(SD_DIR / "stickers" / "rocket_cat.stv", make_rocket_cat_frames(48, 4), fps=6)
    write_stv(SD_DIR / "stickers" / "star_dino.stv", make_star_dino_frames(48, 4), fps=6)

    # Compact 32x32 2-frame fallback sticker embedded in Flash
    fb_frames = [im.resize((32, 32), Image.Resampling.NEAREST) for im in make_tv_buddy_frames(48, 2)]
    write_stv(CORE_ASSETS_DIR / "fallback_sticker.stv", fb_frames, fps=4)

    write_json(
        SD_DIR / "stickers" / "stickers.json",
        {
            "version": 1,
            "stickers": [
                {
                    "id": "tv_buddy",
                    "name": "小电视波波",
                    "pinyin": "xiǎo diàn shì",
                    "file": "tv_buddy.stv",
                    "unlocked_default": True,
                },
                {
                    "id": "rocket_cat",
                    "name": "火箭小猫",
                    "pinyin": "huǒ jiàn xiǎo māo",
                    "file": "rocket_cat.stv",
                    "unlocked_default": True,
                },
                {
                    "id": "star_dino",
                    "name": "星星恐龙",
                    "pinyin": "xīng xīng kǒng lóng",
                    "file": "star_dino.stv",
                    "unlocked_default": False,
                },
            ],
        },
    )

    write_json(
        SD_DIR / "puzzles" / "riddle.json",
        {
            "version": 1,
            "daily_riddle": {
                "prompt": "绿色的草地",
                "pinyin": "lǜ sè de cǎo dì",
                "answer": "lǜ",
                "reward_sticker": "star_dino",
            },
        },
    )

    write_json(
        SD_DIR / "system" / "commands.json",
        {
            "version": 1,
            "commands": [
                {"id": 1, "phrase": "xia yi ge", "action": "next_sticker"},
                {"id": 2, "phrase": "da kai an hao", "action": "show_riddle"},
                {"id": 3, "phrase": "bo fang gu shi", "action": "story_play"},
            ],
        },
    )


if __name__ == "__main__":
    main()
