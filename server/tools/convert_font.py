#!/usr/bin/env python3
"""
나눔고딕 TTF → ESP32 비트맵 폰트 .h 파일 변환기
ASCII 0x20-0x7E + 한글 0xAC00-0xD7A3 (전체 한글 음절)

실행: python tools/convert_font.py
출력: src/fonts/NanumGothic20.h
"""

import re
import sys
import urllib.request
from pathlib import Path
from PIL import Image, ImageDraw, ImageFont

# ─── 설정 ────────────────────────────────────────────────────────────────────
FONT_SIZE = 18        # Pillow 렌더링 크기
CELL_W    = 20        # 셀 너비 (픽셀)
CELL_H    = 20        # 셀 높이 (픽셀)
BPR       = (CELL_W + 7) // 8  # bytes per row = 3
BPG       = BPR * CELL_H       # bytes per glyph = 60

SCRIPT_DIR   = Path(__file__).parent
PROJECT_ROOT = SCRIPT_DIR.parent.parent
FONT_FILE    = SCRIPT_DIR / "NanumGothic.ttf"
OUTPUT       = PROJECT_ROOT / "src" / "fonts" / "NanumGothic20.h"
# ─────────────────────────────────────────────────────────────────────────────


def download_nanum():
    print("나눔고딕 다운로드 중 (Google Fonts)...")
    req = urllib.request.Request(
        "https://fonts.googleapis.com/css?family=Nanum+Gothic",
        headers={"User-Agent": "Mozilla/4.0 (compatible; MSIE 6.0; Windows NT 5.1)"},
    )
    with urllib.request.urlopen(req, timeout=15) as r:
        css = r.read().decode()

    urls = re.findall(r"url\(([^)]+\.ttf)\)", css)
    if not urls:
        print("ERROR: TTF URL을 찾지 못했습니다.")
        print("  NanumGothic.ttf를 직접 다운로드해서 server/tools/ 폴더에 넣어주세요.")
        sys.exit(1)

    url = urls[0].strip("'\"")
    print(f"  URL: {url}")
    urllib.request.urlretrieve(url, FONT_FILE)
    print(f"  저장 완료: {FONT_FILE}")


def render_glyph(font, char):
    """문자를 CELL_W × CELL_H 1-bit 비트맵으로 렌더링"""
    img = Image.new("L", (CELL_W * 2, CELL_H * 2), 255)
    draw = ImageDraw.Draw(img)

    try:
        bbox = font.getbbox(char)
        if bbox and bbox[2] > bbox[0] and bbox[3] > bbox[1]:
            cw = bbox[2] - bbox[0]
            ch = bbox[3] - bbox[1]
            ox = max(0, (CELL_W - cw) // 2) - bbox[0]
            oy = max(0, (CELL_H - ch) // 2) - bbox[1]
            draw.text((ox, oy), char, font=font, fill=0)
    except Exception:
        pass

    img = img.crop((0, 0, CELL_W, CELL_H))

    result = bytearray()
    for row in range(CELL_H):
        for bi in range(BPR):
            byte = 0
            for bit in range(8):
                col = bi * 8 + bit
                if col < CELL_W and img.getpixel((col, row)) < 128:
                    byte |= 0x80 >> bit
            result.append(byte)
    return bytes(result)


def main():
    if not FONT_FILE.exists():
        download_nanum()

    print(f"폰트 로드: {FONT_FILE}")
    font = ImageFont.truetype(str(FONT_FILE), FONT_SIZE)

    OUTPUT.parent.mkdir(parents=True, exist_ok=True)

    # 변환 대상 문자
    chars_ascii  = [chr(c) for c in range(0x20, 0x7F)]      # 95자
    chars_hangul = [chr(c) for c in range(0xAC00, 0xD7A4)]  # 11172자
    all_chars    = chars_ascii + chars_hangul
    total        = len(all_chars)

    print(f"변환 시작: ASCII {len(chars_ascii)}자 + 한글 {len(chars_hangul)}자 = {total}자")
    print(f"셀 크기: {CELL_W}x{CELL_H}, 글자당 {BPG}바이트")
    print(f"예상 비트맵 크기: {total * BPG:,} bytes ({total * BPG // 1024}KB)")

    with open(OUTPUT, "w", encoding="utf-8") as f:
        f.write(f"""\
#pragma once
// NanumGothic {CELL_W}x{CELL_H} 비트맵 폰트 (자동 생성 — convert_font.py)
// ASCII 0x20-0x007E ({len(chars_ascii)}자) + 한글 0xAC00-0xD7A3 ({len(chars_hangul)}자)
// 총 {total}자, 글자당 {BPG}bytes, 전체 {total * BPG:,}bytes

#include <pgmspace.h>

#define NG20_W   {CELL_W}   // 셀 너비
#define NG20_H   {CELL_H}   // 셀 높이
#define NG20_BPR {BPR}      // bytes per row
#define NG20_BPG {BPG}      // bytes per glyph

// 인덱스 규칙:
//   ASCII:  idx = codepoint - 0x0020  (0 ~ 94)
//   한글:   idx = codepoint - 0xAC00 + 95  (95 ~ {95 + len(chars_hangul) - 1})

const uint8_t NanumGothic20_bitmaps[] PROGMEM = {{
""")
        for i, ch in enumerate(all_chars):
            bmp = render_glyph(font, ch)
            hex_vals = ", ".join(f"0x{b:02X}" for b in bmp)
            cp = ord(ch)
            f.write(f"  {hex_vals}, // [{i:5d}] U+{cp:04X}\n")

            if (i + 1) % 1000 == 0:
                pct = (i + 1) / total * 100
                print(f"  {i+1:5d}/{total} ({pct:.0f}%)...")

        f.write("};\n")

    size = OUTPUT.stat().st_size
    print(f"\n완료!")
    print(f"출력: {OUTPUT}")
    print(f"파일 크기: {size:,} bytes ({size // 1024}KB)")


if __name__ == "__main__":
    main()
