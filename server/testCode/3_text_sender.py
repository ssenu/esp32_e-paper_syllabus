"""
LoRa 텍스트 전송 테스트
짧은 문자열을 LoRa로 보내 e-Paper에 표시

실행: uv run text_sender.py

결과: 
전송 #0: "abcdefg"
전송 #1: "test lora-esp"
전송 #2: "hello world"

-> 각 전송이 e-paper에 출력됨
"""

import serial
import time

SERIAL_PORT = "COM4"
BAUD_RATE   = 9600
FREQ_OFFSET = 18       # 868 - 850
DEST_ADDR   = 0xFFFF   # 브로드캐스트
INTERVAL    = 20        # 전송 간격 (초) — e-paper 갱신 시간 고려

MESSAGES = [
    "test text!!! LoRa",
    "1234567890",
]

ser = serial.Serial(SERIAL_PORT, BAUD_RATE, timeout=5)
print(f"연결: {SERIAL_PORT} | {INTERVAL}초 간격 전송\n")

i = 0
try:
    while True:
        msg    = MESSAGES[i % len(MESSAGES)]
        data   = msg.encode("utf-8")
        header = bytes([DEST_ADDR >> 8, DEST_ADDR & 0xFF, FREQ_OFFSET])
        ser.write(header + data)
        print(f"전송 #{i}: \"{msg}\"")
        i += 1
        time.sleep(INTERVAL)
except KeyboardInterrupt:
    print("\n중단.")
finally:
    ser.close()
