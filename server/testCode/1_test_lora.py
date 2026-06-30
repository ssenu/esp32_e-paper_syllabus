"""
두 LoRa HAT 기본 통신 테스트
PC HAT에서 전송 → ESP32 HAT에서 수신 확인

실행법:
  터미널1: uv run test_lora.py send
  터미널2: uv run test_lora.py recv
"""

import sys
import serial
import time

SEND_PORT   = "COM4"   # PC LoRa HAT
RECV_PORT   = "COM5"   # ESP32 LoRa HAT (임시로 USB 연결, 실제 포트 번호 확인 후 수정)
BAUD        = 9600
FREQ_OFFSET = 18       # 868 - 850

def send_test():
    ser = serial.Serial(SEND_PORT, BAUD, timeout=5)
    print(f"송신 시작 ({SEND_PORT})")
    n = 0
    while True:
        msg   = f"HELLO {n}".encode()
        header = bytes([0xFF, 0xFF, FREQ_OFFSET])
        packet = header + msg
        ser.write(packet)
        print(f"  전송 {n}: {packet.hex(' ')}")
        n += 1
        time.sleep(2)

def recv_test():
    ser = serial.Serial(RECV_PORT, BAUD, timeout=5)
    print(f"수신 대기 ({RECV_PORT}) — 데이터 기다리는 중...")
    while True:
        if ser.in_waiting > 0:
            time.sleep(0.3)
            data = ser.read(ser.in_waiting)
            print(f"\n  수신 ({len(data)} bytes): {data.hex(' ')}")
            if len(data) > 3:
                print(f"  메시지: {data[3:]}")

if __name__ == "__main__":
    if len(sys.argv) < 2 or sys.argv[1] not in ("send", "recv"):
        print("사용법: python test_lora.py send|recv")
        print(f"  SEND_PORT: {SEND_PORT}")
        print(f"  RECV_PORT: {RECV_PORT}  ← 실제 COM 번호로 수정 필요")
        sys.exit(1)
    if sys.argv[1] == "send":
        send_test()
    else:
        recv_test()
