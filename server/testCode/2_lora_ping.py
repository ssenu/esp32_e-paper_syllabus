"""
LoRa 통신 간단 테스트 — 짧은 PING 메시지 전송
ESP32 시리얼 모니터에서 수신 확인용

실행: uv run lora_ping.py
"""

import serial
import struct
import time

SERIAL_PORT  = "COM4"
BAUD_RATE    = 9600
FREQ_OFFSET  = 18      # 868 - 850
DEST_ADDR    = 0xFFFF  # 브로드캐스트

ser = serial.Serial(SERIAL_PORT, BAUD_RATE, timeout=5)
print(f"LoRa HAT 연결: {SERIAL_PORT}")
print("PING 전송 시작 (3초 간격) — Ctrl+C로 중단\n")

n = 0
try:
    while True:
        # 5바이트 프로토콜 헤더 + 짧은 데이터
        payload  = struct.pack(">BHH", 0, n, 10) + f"PING{n:03d}".encode()
        packet   = bytes([DEST_ADDR >> 8, DEST_ADDR & 0xFF, FREQ_OFFSET]) + payload
        ser.write(packet)
        print(f"  전송 #{n:3d}: {packet.hex(' ')}")
        n += 1
        time.sleep(3)
except KeyboardInterrupt:
    print("\n중단.")
finally:
    ser.close()
