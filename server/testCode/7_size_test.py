#!/usr/bin/env python3
"""
LoRa 한 패킷 최대 전송 크기 측정 송신기

페이로드 크기를 점점 키워가며 전송 → ESP32(lora_size_test.cpp)의 시리얼 모니터에서
got(실제 도착)와 sent(의도한 크기)를 비교해 어디서 잘리는지 확인.

페이로드 규칙:
  payload[0]      = 페이로드 크기 N (<=255)
  payload[1..N-1] = 1,2,3,... (mod 256)

전송: [ADDH][ADDL][CH] 라우팅 헤더(3B) + payload(N B)

실행: uv run --with pyserial server/testCode/7_size_test.py
"""

import serial
import sys
import time

SERIAL_PORT = "COM4"
BAUD_RATE   = 9600
DEST_ADDR   = 0xFFFF   # 브로드캐스트
FREQ_OFFSET = 18       # 868 - 850

# 측정할 페이로드 크기들 (작게 시작 → 점점 크게)
SIZES      = [5, 10, 15, 20, 30, 40, 50, 60, 80, 100, 120, 160, 200, 240]
REPEAT     = 2     # 각 크기를 몇 번 보낼지 (유실은 확률적이라 반복)
PKT_DELAY  = 2.0   # 패킷 간 대기 (초) — ESP32 수신/출력 여유


def make_payload(n: int) -> bytes:
    if n < 1:
        return b""
    body = bytes([n]) + bytes([(i % 256) for i in range(1, n)])
    return body[:n]


def main():
    try:
        ser = serial.Serial(SERIAL_PORT, BAUD_RATE, timeout=2)
    except Exception as e:
        print(f"포트 오류({SERIAL_PORT}): {e}")
        sys.exit(1)

    header = bytes([DEST_ADDR >> 8, DEST_ADDR & 0xFF, FREQ_OFFSET])
    print(f"연결: {SERIAL_PORT} @ {BAUD_RATE}baud")
    print(f"라우팅 헤더(3B) + payload(N B) 전송, {PKT_DELAY}초 간격\n")
    print("ESP32 시리얼 모니터에서 got==sent(OK) 가 유지되는 최대 크기를 확인하세요.\n")

    try:
        for n in SIZES:
            payload = make_payload(n)
            for r in range(REPEAT):
                ser.write(header + payload)
                total = len(header) + len(payload)
                print(f"→ sent payload={n:3d}B  (전체 {total:3d}B, "
                      f"#{r + 1}/{REPEAT})  first={payload[1] if n > 1 else '-'} "
                      f"last={payload[-1]}")
                time.sleep(PKT_DELAY)
            print()
    except KeyboardInterrupt:
        print("\n중단")
    finally:
        ser.close()
        print("전송 종료")


if __name__ == "__main__":
    main()
