#!/usr/bin/env python3
"""
LoRa 29바이트 패킷 전송 속도 / 버퍼 한계 측정 송신기

핵심 결과 (실측):
  - 패킷 간 UART 간격은 거의 무관 — 송신 HAT이 버퍼에 모아 공중 속도로 배출.
  - 공중 전송 처리량 ≈ 88~90 B/s (29B 패킷당 ≈ 325ms, ≈ 3패킷/초).
  - 한 번에 몰아넣기: N=30(960B)까지 무손실, N=40(1280B)부터 꼬리 유실 시작
    → HAT 내부 버퍼 ≈ 1KB. 그 이상 한꺼번에 밀어넣으면 뒤쪽 패킷이 버려짐.

권장 패턴: ① 패킷당 ~330ms 간격으로 페이싱, 또는
           ② ≤30패킷(~900B)씩 보내고 공중 전송이 빠질 때까지(패킷수×0.33s) 대기.

프레임(29B): [0xAA][seq][burst][N][0 채움 x25]
전송: [ADDH][ADDL][CH](3B) + frame(29B)

실행: uv run --with pyserial server/testCode/8_rate_test.py
"""

import serial, sys, time

SERIAL_PORT = "COM4"
BAUD_RATE   = 9600
DEST_ADDR   = 0xFFFF
FREQ_OFFSET = 18

# 간격0으로 N개 몰아넣고 충분히 대기하며 버퍼 한계/처리량 측정
NS        = [15, 20, 25, 30, 40]
DRAIN_S   = 18.0    # 버스트 사이 공중 전송 배출 대기(초) — 큰 N도 다 빠지도록 넉넉히

def frame(seq, burst, n):
    return bytes([0xAA, seq & 0xFF, burst & 0xFF, n & 0xFF]) + bytes(25)

def main():
    try:
        ser = serial.Serial(SERIAL_PORT, BAUD_RATE, timeout=2)
    except Exception as e:
        print(f"포트 오류({SERIAL_PORT}): {e}"); sys.exit(1)

    h = bytes([DEST_ADDR >> 8, DEST_ADDR & 0xFF, FREQ_OFFSET])
    print(f"연결 {SERIAL_PORT}. 간격0으로 N개 몰아넣기: {NS}, drain {DRAIN_S}s\n")
    print("ESP32(lora_rate_test.cpp) 시리얼 모니터에서 span/유실을 확인하세요.\n")

    for burst, n in enumerate(NS):
        for seq in range(n):
            ser.write(h + frame(seq, burst, n))
        ser.flush()
        print(f">>> burst id={burst} N={n}  ({n * 32}B 몰아넣기)", flush=True)
        time.sleep(DRAIN_S)

    ser.close()
    print("전송 종료")

if __name__ == "__main__":
    main()
