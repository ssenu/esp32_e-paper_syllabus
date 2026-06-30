#!/usr/bin/env python3
"""
고정 텍스트 -> PROGMEM 비트맵 헤더 생성기

출력 (인자 없으면 esp32Paper/src/fonts/):
  StatusImages.h  - 상태 레이블 (수업중 등) 대형
  LabelImages.h   - UI 레이블 (과목명 등) Bold
  TimeGlyphs.h    - 시간 문자 (0~9 : - space) 비례폭

실행:
  python generate_images.py [출력_디렉터리]
"""
import sys
from PIL import Image, ImageDraw, ImageFont
from pathlib import Path

SCRIPT_DIR   = Path(__file__).parent
FONT_FILE    = SCRIPT_DIR / "NanumGothic.ttf"

if len(sys.argv) > 1:
    FONTS_DIR = Path(sys.argv[1])
else:
    FONTS_DIR = SCRIPT_DIR.parent.parent / "src" / "fonts"


# ─── 공통 렌더 유틸 ──────────────────────────────────────────────────────────

def _serialize(img_l, x1, y1, x2, y2):
    """L 모드 이미지에서 (x1,y1)~(x2,y2) 영역을 1-bit MSB-first 배열로 직렬화"""
    cropped = img_l.crop((x1, y1, x2, y2))
    w, h    = cropped.size
    bpr     = (w + 7) // 8
    data    = bytearray()
    for row in range(h):
        for bi in range(bpr):
            byte = 0
            for bit in range(8):
                col = bi * 8 + bit
                if col < w and cropped.getpixel((col, row)) < 128:
                    byte |= 0x80 >> bit
            data.append(byte)
    return bytes(data), w, h


def render_tight(text, font, padding=3, stroke_width=0):
    """텍스트를 실제 픽셀 범위(타이트 크롭)로 렌더링 -> (bytes, w, h)"""
    img  = Image.new("L", (2000, 500), 255)
    draw = ImageDraw.Draw(img)
    draw.text((200, 150), text, font=font, fill=0,
              stroke_width=stroke_width, stroke_fill=0)
    inv  = img.point(lambda v: 255 - v)
    bbox = inv.getbbox()
    if not bbox:
        return None, 0, 0
    x1 = max(0, bbox[0] - padding)
    y1 = max(0, bbox[1] - padding)
    x2 = min(img.width,  bbox[2] + padding)
    y2 = min(img.height, bbox[3] + padding)
    return _serialize(img, x1, y1, x2, y2)


def get_ref_y(font, ref_char="0", pad=2):
    """기준 문자("0")의 y 범위 반환 — 시간 글리프 공통 셀 높이 기준"""
    img  = Image.new("L", (200, 200), 255)
    draw = ImageDraw.Draw(img)
    draw.text((50, 50), ref_char, font=font, fill=0)
    inv  = img.point(lambda v: 255 - v)
    bbox = inv.getbbox()
    return max(0, bbox[1] - pad), min(img.height, bbox[3] + pad)


def render_glyph_fixed_y(ch, font, ref_y1, ref_y2, x_pad=2):
    """단일 문자를 고정 y범위(공통 셀 높이), 타이트 x폭으로 렌더링"""
    img  = Image.new("L", (200, 200), 255)
    draw = ImageDraw.Draw(img)
    draw.text((50, 50), ch, font=font, fill=0)
    inv  = img.point(lambda v: 255 - v)
    bbox = inv.getbbox()
    if not bbox:
        return None, 0, 0
    x1 = max(0, bbox[0] - x_pad)
    x2 = min(img.width, bbox[2] + x_pad)
    return _serialize(img, x1, ref_y1, x2, ref_y2)


# ─── 헤더 쓰기 유틸 ──────────────────────────────────────────────────────────

def write_image_def(f, varname, data, w, h):
    f.write(f"// {varname}: {w}x{h}px  ({len(data)} bytes)\n")
    f.write(f"#define {varname}_W {w}\n")
    f.write(f"#define {varname}_H {h}\n")
    hex_vals = [f"0x{b:02X}" for b in data]
    chunks   = [", ".join(hex_vals[i:i+16]) for i in range(0, len(hex_vals), 16)]
    f.write(f"static const uint8_t {varname}_bmp[] PROGMEM = {{\n")
    f.write(",\n".join(f"  {c}" for c in chunks))
    f.write(f"\n}};\n\n")


# ─── StatusImages.h ──────────────────────────────────────────────────────────

def gen_status_images(font_size=110):
    font   = ImageFont.truetype(str(FONT_FILE), font_size)
    labels = [
        ("SI_SUEOP",    "수업중"),
        ("SI_SWISI",    "쉬는시간"),
        ("SI_SIHEOM",   "시험중"),
        ("SI_HYUKANG",  "휴강"),
        ("SI_BIN",      "빈강의실"),
        ("SI_TEUKGANG", "특강"),
        ("SI_SEOLJEONG", "설정모드"),
        ("SI_DAEGI",     "대기중"),
    ]
    out = FONTS_DIR / "StatusImages.h"
    with open(out, "w", encoding="utf-8") as f:
        f.write("#pragma once\n")
        f.write("// 상태 레이블 이미지 (자동 생성 — generate_images.py)\n\n")
        f.write("#include <pgmspace.h>\n\n")
        for varname, text in labels:
            data, w, h = render_tight(text, font, padding=4)
            if data:
                write_image_def(f, varname, data, w, h)
                print(f"  [{varname}] '{text}': {w}x{h}px  {len(data):,}B")
    print(f"  -> {out}\n")


# ─── LabelImages.h ───────────────────────────────────────────────────────────

def gen_label_images(font_size=20):
    font   = ImageFont.truetype(str(FONT_FILE), font_size)
    labels = [
        ("LI_GWAMOK",    "과목명"),
        ("LI_GYOSU",     "담당교수"),
        ("LI_GANGSIGAN", "강의시간"),
        ("LI_IJEON",     "이전 수업"),
        ("LI_DAEUM",     "다음 수업"),
        ("LI_EOPEUM",    "없음"),
    ]
    out = FONTS_DIR / "LabelImages.h"
    with open(out, "w", encoding="utf-8") as f:
        f.write("#pragma once\n")
        f.write("// UI 레이블 이미지 (자동 생성 — generate_images.py)\n\n")
        f.write("#include <pgmspace.h>\n\n")
        for varname, text in labels:
            data, w, h = render_tight(text, font, padding=2, stroke_width=1)
            if data:
                write_image_def(f, varname, data, w, h)
                print(f"  [{varname}] '{text}': {w}x{h}px  {len(data):,}B")
    print(f"  -> {out}\n")


# ─── TimeGlyphs.h ────────────────────────────────────────────────────────────

def gen_time_glyphs(font_size=26):
    font     = ImageFont.truetype(str(FONT_FILE), font_size)
    ry1, ry2 = get_ref_y(font, "0", pad=2)
    cell_h   = ry2 - ry1

    chars = [
        ("TG_DASH",  "-"),
        ("TG_COLON", ":"),
        ("TG_0", "0"), ("TG_1", "1"), ("TG_2", "2"),
        ("TG_3", "3"), ("TG_4", "4"), ("TG_5", "5"),
        ("TG_6", "6"), ("TG_7", "7"), ("TG_8", "8"),
        ("TG_9", "9"),
    ]

    out = FONTS_DIR / "TimeGlyphs.h"
    with open(out, "w", encoding="utf-8") as f:
        f.write("#pragma once\n")
        f.write("// 시간 문자 비트맵 (자동 생성 — generate_images.py)\n\n")
        f.write("#include <pgmspace.h>\n\n")
        f.write(f"#define TG_H       {cell_h}  // 공통 셀 높이 (px)\n")
        f.write( "#define TG_SPACE_W  8         // 공백 너비\n\n")

        for varname, ch in chars:
            data, w, h = render_glyph_fixed_y(ch, font, ry1, ry2)
            if data:
                write_image_def(f, varname, data, w, h)
                print(f"  [{varname}] '{ch}': {w}x{h}px  {len(data):,}B")

        f.write("struct TimeGlyph { uint16_t w, h; const uint8_t* bmp; };\n\n")

        f.write("static inline TimeGlyph getTimeGlyph(char c) {\n")
        f.write("    switch (c) {\n")
        f.write("        case ' ': return {TG_SPACE_W, 0,          nullptr};\n")
        f.write("        case '-': return {TG_DASH_W,  TG_DASH_H,  TG_DASH_bmp};\n")
        f.write("        case ':': return {TG_COLON_W, TG_COLON_H, TG_COLON_bmp};\n")
        for d in range(10):
            f.write(f"        case '{d}': return {{TG_{d}_W, TG_{d}_H, TG_{d}_bmp}};\n")
        f.write("        default:  return {0, 0, nullptr};\n")
        f.write("    }\n}\n\n")

        f.write("static inline int16_t timeStrWidth(const char* s) {\n")
        f.write("    int16_t w = 0;\n")
        f.write("    for (; *s; s++) {\n")
        f.write("        TimeGlyph g = getTimeGlyph(*s);\n")
        f.write("        if (g.w) w += g.w + 1;\n")
        f.write("    }\n")
        f.write("    return w > 0 ? w - 1 : 0;\n")
        f.write("}\n")

    print(f"  -> {out}\n")


# ─── AsciiGlyphs.h ───────────────────────────────────────────────────────────

def gen_ascii_glyphs(font_size=54):
    font     = ImageFont.truetype(str(FONT_FILE), font_size)
    ry1, ry2 = get_ref_y(font, "0", pad=2)
    cell_h   = ry2 - ry1

    out = FONTS_DIR / "AsciiGlyphs.h"
    entries = []  # (code, varname|None, w, h)  — varname None이면 빈 칸/공백
    with open(out, "w", encoding="utf-8") as f:
        f.write("#pragma once\n")
        f.write("// ASCII 글리프 비트맵 (자동 생성 — generate_images.py)\n\n")
        f.write("#include <pgmspace.h>\n")
        f.write("#include <string.h>\n\n")
        f.write(f"#define AG_H       {cell_h}   // 공통 셀 높이 (px)\n")
        f.write( "#define AG_FIRST   0x20\n")
        f.write( "#define AG_LAST    0x7E\n")
        f.write( "#define AG_SPACE_W 14          // 공백 너비\n\n")

        for code in range(0x20, 0x7F):
            ch = chr(code)
            if ch == " ":
                entries.append((code, None, "SPACE", 0))
                continue
            varname = f"AG_{code}"
            data, w, h = render_glyph_fixed_y(ch, font, ry1, ry2)
            if data:
                write_image_def(f, varname, data, w, h)
                entries.append((code, varname, w, h))
                print(f"  [{varname}] '{ch}': {w}x{h}px  {len(data):,}B")
            else:
                entries.append((code, None, 0, 0))

        f.write("struct AsciiGlyph { uint16_t w, h; const uint8_t* bmp; };\n\n")
        f.write("static const AsciiGlyph AG_TABLE[AG_LAST - AG_FIRST + 1] PROGMEM = {\n")
        for code, varname, w, h in entries:
            ch = chr(code)
            if w == "SPACE":
                f.write(f"  {{AG_SPACE_W, 0, nullptr}},   // 0x{code:02X} space\n")
            elif varname is None:
                f.write(f"  {{0, 0, nullptr}},            // 0x{code:02X}\n")
            else:
                f.write(f"  {{{varname}_W, {varname}_H, {varname}_bmp}},  // 0x{code:02X} '{ch}'\n")
        f.write("};\n\n")

        f.write("static inline AsciiGlyph getAsciiGlyph(char c) {\n")
        f.write("    if ((uint8_t)c < AG_FIRST || (uint8_t)c > AG_LAST) return {0, 0, nullptr};\n")
        f.write("    AsciiGlyph g;\n")
        f.write("    memcpy_P(&g, &AG_TABLE[(uint8_t)c - AG_FIRST], sizeof(g));\n")
        f.write("    return g;\n")
        f.write("}\n\n")

        f.write("static inline int16_t asciiStrWidth(const char* s) {\n")
        f.write("    int16_t w = 0;\n")
        f.write("    for (; *s; s++) {\n")
        f.write("        AsciiGlyph g = getAsciiGlyph(*s);\n")
        f.write("        if (g.w) w += g.w + 1;\n")
        f.write("    }\n")
        f.write("    return w > 0 ? w - 1 : 0;\n")
        f.write("}\n")
    print(f"  -> {out}\n")


# ─── main ─────────────────────────────────────────────────────────────────────

if __name__ == "__main__":
    FONTS_DIR.mkdir(parents=True, exist_ok=True)
    print(f"폰트: {FONT_FILE}")
    print(f"출력: {FONTS_DIR}\n")

    print("[1/3] StatusImages.h 생성 중...")
    gen_status_images(font_size=110)

    print("[2/3] LabelImages.h 생성 중...")
    gen_label_images(font_size=20)

    print("[3/4] TimeGlyphs.h 생성 중...")
    gen_time_glyphs(font_size=26)

    print("[4/4] AsciiGlyphs.h 생성 중...")
    gen_ascii_glyphs(font_size=54)

    print("완료!")
