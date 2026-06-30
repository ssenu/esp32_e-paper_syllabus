"""
PDF → 마크다운 형식 텍스트 변환 + LoRa 전송

변환 규칙:
  폰트 크기 18pt 이상  → # 대제목
  폰트 크기 13pt 이상  → ## 소제목
  테이블 감지 시       → ---\n|셀|셀|\n---
  일반 텍스트          → 그대로

실행: uv run mainCode/rendering.py <pdf_path> [page_num]
"""

import sys
import struct
import time
import serial
import fitz  # PyMuPDF

# ─── LoRa 설정 ──────────────────────────────────────────────────────────────
SERIAL_PORT = "COM4"
BAUD_RATE   = 9600
FREQ_OFFSET = 18
DEST_ADDR   = 0xFFFF
CHUNK_SIZE  = 20     # HAT UART 타임아웃 한계: 3(라우팅)+6(헤더)+20(데이터)=29B
PKT_DELAY   = 1.0   # 패킷 간 대기 (초)
# ────────────────────────────────────────────────────────────────────────────

MAX_CELL_LEN = 12   # 테이블 셀 최대 글자 수 (화면 너비 고려)
MAX_COL      = 6    # 테이블 최대 컬럼 수


def _trim(text: str) -> str:
    return text.replace("\n", " ").strip()


def _format_table(table_data: list[list]) -> list[str]:
    """PyMuPDF 테이블 데이터 → 마크다운 행 리스트"""
    if not table_data:
        return []
    col_count = min(max(len(row) for row in table_data), MAX_COL)
    lines = ["---"]
    for row in table_data:
        cells = []
        for i in range(col_count):
            cell = _trim(str(row[i]) if i < len(row) and row[i] else "")
            cell = cell[:MAX_CELL_LEN]
            cells.append(cell)
        lines.append("|" + "|".join(cells) + "|")
    lines.append("---")
    return lines


def pdf_to_markdown(pdf_path: str, page_num: int = 0) -> str:
    """PDF 페이지를 마크다운 형식 문자열로 변환"""
    doc  = fitz.open(pdf_path)
    page = doc[page_num]

    # ── 테이블 감지 ──────────────────────────────────────────────────────────
    table_bboxes = []
    table_lines  = []
    try:
        tabs = page.find_tables()
        for tab in tabs.tables:
            table_bboxes.append(fitz.Rect(tab.bbox))
            table_lines.extend(_format_table(tab.extract()))
    except AttributeError:
        pass  # 구버전 PyMuPDF: find_tables() 없음

    # ── 텍스트 블록 추출 ─────────────────────────────────────────────────────
    blocks = page.get_text("dict", flags=fitz.TEXT_PRESERVE_WHITESPACE)["blocks"]
    output = []

    for block in blocks:
        if block.get("type") != 0:
            continue

        # 테이블 영역 안의 텍스트는 건너뜀 (테이블로 별도 처리)
        bx0, by0, bx1, by1 = block["bbox"]
        if any(fitz.Rect(bx0, by0, bx1, by1).intersects(tr) for tr in table_bboxes):
            continue

        for line in block["lines"]:
            spans = line.get("spans", [])
            if not spans:
                continue
            text = "".join(s["text"] for s in spans).strip()
            if not text:
                continue
            size  = spans[0].get("size", 12)
            flags = spans[0].get("flags", 0)
            bold  = bool(flags & (1 << 4))

            if size >= 18 or (size >= 14 and bold):
                output.append(f"#{text}")
            elif size >= 13:
                output.append(f"##{text}")
            else:
                output.append(text)

    # 테이블을 마지막에 추가 (위치 기반 삽입은 복잡하므로 단순화)
    if table_lines:
        output.append("")
        output.extend(table_lines)

    return "\n".join(output)


def send_text_lora(ser: serial.Serial, page_num: int, text: str) -> None:
    """마크다운 텍스트를 LoRa로 청크 분할 전송"""
    data   = text.encode("utf-8")
    total  = (len(data) + CHUNK_SIZE - 1) // CHUNK_SIZE
    header = bytes([DEST_ADDR >> 8, DEST_ADDR & 0xFF, FREQ_OFFSET])

    print(f"  텍스트 {len(data)} bytes → {total} 패킷 전송 시작")

    for seq in range(total):
        chunk      = data[seq * CHUNK_SIZE:(seq + 1) * CHUNK_SIZE]
        # DLEN 포함 6바이트 헤더: [PAGE][SEQ 2B][TOTAL 2B][DLEN]
        pkt_header = struct.pack(">BHHB", page_num, seq, total, len(chunk))
        ser.write(header + pkt_header + chunk)
        print(f"    [{seq + 1:3d}/{total}] {len(chunk)} bytes")
        time.sleep(PKT_DELAY)

    print("  전송 완료")


def main():
    if len(sys.argv) < 2:
        print(__doc__)
        print("사용법: uv run mainCode/rendering.py <pdf_path> [page_num]")
        sys.exit(1)

    pdf_path = sys.argv[1]
    page_num = int(sys.argv[2]) if len(sys.argv) > 2 else 0

    print(f"PDF 변환 중: {pdf_path}  (페이지 {page_num + 1})")
    md = pdf_to_markdown(pdf_path, page_num)

    print("\n─── 변환 결과 미리보기 ───")
    print(md)
    print("─" * 40)
    print(f"총 {len(md.encode())} bytes\n")

    ser = serial.Serial(SERIAL_PORT, BAUD_RATE, timeout=5)
    print(f"LoRa 전송 ({SERIAL_PORT})")
    send_text_lora(ser, page_num, md)
    ser.close()


if __name__ == "__main__":
    main()
