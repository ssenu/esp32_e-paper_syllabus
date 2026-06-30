#!/usr/bin/env python3
"""
LoRa 레이아웃 테스트 송신기
사용자 입력 → [CMD][LAYOUT][요일][HH][MM] 5바이트 전송

실행: uv run --with pyserial testCode/6_test_scheduler.py
"""

import serial
import sys

SERIAL_PORT  = "COM4"
BAUD_RATE    = 9600
DEST_ADDR    = 0xFFFF  # 브로드캐스트
FREQ_OFFSET  = 18      # 868 - 850

DAY_MAP = {"월": 1, "화": 2, "수": 3, "목": 4, "금": 5, "토": 6, "일": 7}
LAYOUT_NAMES = {
    1: "수업중",
    2: "쉬는시간",
    3: "휴강",
    4: "빈강의실",
    5: "시험중",
    6: "특강",
}
CMD_UPDATE = 0x01


def main():
    try:
        ser = serial.Serial(SERIAL_PORT, BAUD_RATE, timeout=2)
        print(f"연결: {SERIAL_PORT} @ {BAUD_RATE}baud\n")
    except Exception as e:
        print(f"포트 오류: {e}")
        sys.exit(1)

    try:
        while True:
            print("─" * 30)
            try:
                # 레이아웃 선택
                print("레이아웃:")
                for k, v in LAYOUT_NAMES.items():
                    print(f"  {k} = {v}")
                layout = int(input("번호 입력: ").strip())
                if layout not in LAYOUT_NAMES:
                    print("1~5 사이로 입력하세요")
                    continue

                # 요일
                day_str = input("요일 (월/화/수/목/금/토/일): ").strip()
                if day_str not in DAY_MAP:
                    print("올바른 요일을 입력하세요")
                    continue
                day = DAY_MAP[day_str]

                # 시간
                time_str = input("시간 (HH:MM): ").strip()
                parts = time_str.split(":")
                if len(parts) != 2:
                    print("시간 형식은 HH:MM 이어야 합니다")
                    continue
                hh, mm = int(parts[0]), int(parts[1])
                if not (0 <= hh <= 23):
                    print("시(HH)는 0~23 사이여야 합니다")
                    continue
                if not (0 <= mm <= 59):
                    print("분(MM)은 0~59 사이여야 합니다")
                    continue

                # 전송: [ADDH][ADDL][CH] 헤더 + [CMD][LAYOUT][DAY][HH][MM]
                header = bytes([DEST_ADDR >> 8, DEST_ADDR & 0xFF, FREQ_OFFSET])
                data   = bytes([CMD_UPDATE, layout, day, hh, mm])
                packet = header + data
                ser.write(packet)
                print(f"→ 전송: {packet.hex()}  ({LAYOUT_NAMES[layout]}, {day_str} {hh:02d}:{mm:02d})\n")

            except ValueError:
                print("숫자 형식을 확인하세요")
            except KeyboardInterrupt:
                print("\n종료")
                break
    finally:
        ser.close()


if __name__ == "__main__":
    main()
