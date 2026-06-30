#!/usr/bin/env python3
"""
LoRa로 운영 중 schedule.json 수정 (1단계: 슬롯 패치 + ACK 청취)

프레임(라우팅 헤더 [ADDH][ADDL][CH] 뒤에 붙음):
  [CMD_SCHED_PATCH=0x02][len][bld][roomH][roomL][txn][op][day]...[crc8]
    len  = 프레임 전체 길이(CMD~CRC 포함)
    crc8 = fr[0..len-2] 위에 CRC-8/SMBus(poly 0x07, init 0x00)
  op:
    OP_SET=1  [day][sH][sM][eH][eM][type][subjLen][subj…][profLen][prof…]
    OP_DEL=2  [day][sH][sM]
    OP_CLEAR_DAY=3 [day]

ACK(ESP→서버, 라우팅 헤더 없이 페이로드만 도착):
  [CMD_ACK=0x10][bld][roomH][roomL][txn][status][detail]   (7B)
  status: 0x00 OK / 0x01 bad-crc / 0x02 bad-json / 0x03 missing

실행: uv run --with pyserial server/testCode/9_lora_schedule_edit.py
"""

import serial
import sys
import time

SERIAL_PORT = "COM4"
BAUD_RATE   = 9600
DEST_ADDR   = 0xFFFF       # 브로드캐스트(타겟은 페이로드 bld/room으로 구분)
FREQ_OFFSET = 18           # 868 - 850

CMD_SCHED_PATCH = 0x02
CMD_ACK         = 0x10
OP_SET, OP_DEL, OP_CLEAR_DAY = 1, 2, 3

DAY_MAP  = {"월": 1, "화": 2, "수": 3, "목": 4, "금": 5, "토": 6, "일": 7}
TYPE_MAP = {"수업": 1, "시험": 2}

ACK_STATUS = {0x00: "OK", 0x01: "bad-crc", 0x02: "bad-json", 0x03: "missing"}

RETRIES   = 4             # 트랜잭션당 최대 송신 횟수
ACK_WAIT  = 2.0           # ACK 대기(초)


def crc8(data: bytes) -> int:
    """CRC-8/SMBus (poly 0x07, init 0x00) — ESP crc8()와 동일."""
    c = 0
    for b in data:
        c ^= b
        for _ in range(8):
            c = ((c << 1) ^ 0x07) & 0xFF if (c & 0x80) else (c << 1) & 0xFF
    return c


def parse_room(s: str):
    """'E803' → ('E', 803)."""
    s = s.strip().upper()
    if not s or s[0] not in "EASM" or not s[1:].isdigit():
        raise ValueError("강의실 형식 예: E803")
    return s[0], int(s[1:])


def build_patch(bld: str, room: int, txn: int, body: bytes) -> bytes:
    """body = [op][day]...  → 라우팅 헤더 + 완성 프레임."""
    head = bytes([CMD_SCHED_PATCH, 0,            # len 자리(아래서 채움)
                  ord(bld), (room >> 8) & 0xFF, room & 0xFF, txn]) + body
    frame = bytearray(head)
    frame[1] = len(frame) + 1                    # +1 = 뒤에 붙을 crc 바이트
    frame.append(crc8(bytes(frame)))
    routing = bytes([DEST_ADDR >> 8, DEST_ADDR & 0xFF, FREQ_OFFSET])
    return routing + bytes(frame)


def body_set(day, sH, sM, eH, eM, typ, subj, prof) -> bytes:
    sb = subj.encode("utf-8")
    pb = prof.encode("utf-8")
    return (bytes([OP_SET, day, sH, sM, eH, eM, typ, len(sb)]) + sb
            + bytes([len(pb)]) + pb)


def body_del(day, sH, sM) -> bytes:
    return bytes([OP_DEL, day, sH, sM])


def body_clear(day) -> bytes:
    return bytes([OP_CLEAR_DAY, day])


def read_ack(ser, txn: int):
    """ACK_WAIT 동안 [0x10 ...7B] 프레임을 찾아 txn 일치 시 (status, detail) 반환."""
    deadline = time.time() + ACK_WAIT
    buf = bytearray()
    while time.time() < deadline:
        chunk = ser.read(ser.in_waiting or 1)
        if chunk:
            buf += chunk
            # 0x10으로 시작하는 7바이트 프레임 탐색
            while len(buf) >= 7:
                if buf[0] != CMD_ACK:
                    buf.pop(0)
                    continue
                f = buf[:7]
                buf = buf[7:]
                a_txn, status, detail = f[4], f[5], f[6]
                if a_txn == txn:
                    return status, detail
        else:
            time.sleep(0.02)
    return None


def send_txn(ser, packet: bytes, txn: int):
    for attempt in range(1, RETRIES + 1):
        ser.reset_input_buffer()
        ser.write(packet)
        ser.flush()
        print(f"  → 송신 #{attempt} ({len(packet)}B)  txn={txn}")
        ack = read_ack(ser, txn)
        if ack is None:
            print("    (ACK 없음 — 재전송)")
            continue
        status, detail = ack
        name = ACK_STATUS.get(status, f"0x{status:02X}")
        print(f"    ← ACK status={name} detail={detail}")
        if status == 0x00:
            return True
        if status in (0x01,):     # bad-crc → 재전송 의미 있음
            continue
        return False              # bad-json 등은 재전송해도 동일
    print("    ✗ 실패(재시도 소진)")
    return False


def ask_time(label):
    hh, mm = input(f"{label} (HH:MM): ").strip().split(":")
    return int(hh), int(mm)


def main():
    try:
        ser = serial.Serial(SERIAL_PORT, BAUD_RATE, timeout=0.1)
    except Exception as e:
        print(f"포트 오류({SERIAL_PORT}): {e}")
        sys.exit(1)
    print(f"연결: {SERIAL_PORT} @ {BAUD_RATE}baud\n")

    txn = 0
    try:
        while True:
            print("─" * 34)
            print("op:  1=수업 변경/추가(SET)  2=삭제(DEL)  3=요일 비우기(CLEAR)")
            op = input("op (1/2/3, q=종료): ").strip()
            if op == "q":
                break
            bld, room = parse_room(input("강의실 (예: E803): "))
            day_str = input("요일 (월~일): ").strip()
            if day_str not in DAY_MAP:
                print("올바른 요일 아님"); continue
            day = DAY_MAP[day_str]

            if op == "1":
                sH, sM = ask_time("시작")
                eH, eM = ask_time("종료")
                subj = input("과목명: ").strip()
                prof = input("교수명: ").strip()
                t = input("유형 (수업/시험, 기본 수업): ").strip() or "수업"
                typ = TYPE_MAP.get(t, 1)
                body = body_set(day, sH, sM, eH, eM, typ, subj, prof)
            elif op == "2":
                sH, sM = ask_time("삭제할 슬롯 시작")
                body = body_del(day, sH, sM)
            elif op == "3":
                body = body_clear(day)
            else:
                print("op는 1/2/3"); continue

            txn = (txn + 1) & 0xFF
            packet = build_patch(bld, room, txn, body)
            print(f"  프레임 hex: {packet.hex()}")
            ok = send_txn(ser, packet, txn)
            print("  결과:", "✓ 적용됨" if ok else "✗ 미적용")
            print()
    except (KeyboardInterrupt, EOFError):
        print("\n종료")
    finally:
        ser.close()


if __name__ == "__main__":
    main()
