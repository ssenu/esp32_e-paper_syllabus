#!/usr/bin/env python3
"""
LoRa 시간 동기화 송신기 — ESP 자율 렌더링용 시계 맞추기

프레임(라우팅 헤더 [ADDH][ADDL][CH] 뒤):
  [CMD_TIME=0x05][epoch_4B big-endian]   (브로드캐스트, ACK 없음)
  epoch = UTC 초. ESP가 TZ=KST-9 로 KST 변환해 사용.

ESP 동작: CMD_TIME 수신 → settimeofday → 자율 렌더(상태 변화 시).

실행:
  uv run --with pyserial server/testCode/10_lora_time_sync.py            # 현재 시각 1회 송신
  uv run --with pyserial server/testCode/10_lora_time_sync.py --loop     # 매시 정각마다 반복
  uv run --with pyserial server/testCode/10_lora_time_sync.py "2026-06-16 10:30"  # 특정 KST 시각(테스트)
"""

import calendar
import datetime
import sys
import time

import serial

SERIAL_PORT = "COM4"
BAUD_RATE   = 9600
DEST_ADDR   = 0xFFFF       # 브로드캐스트
FREQ_OFFSET = 18           # 868 - 850
CMD_TIME    = 0x05


def build_time(epoch: int) -> bytes:
    """라우팅 헤더 + [CMD_TIME][epoch_4B big-endian]."""
    e = int(epoch) & 0xFFFFFFFF
    header = bytes([DEST_ADDR >> 8, DEST_ADDR & 0xFF, FREQ_OFFSET])
    return header + bytes([CMD_TIME, (e >> 24) & 0xFF, (e >> 16) & 0xFF,
                           (e >> 8) & 0xFF, e & 0xFF])


def kst_to_epoch(s: str) -> int:
    """'2026-06-16 10:30' (KST) → UTC epoch. 초 생략 가능."""
    for fmt in ("%Y-%m-%d %H:%M:%S", "%Y-%m-%d %H:%M"):
        try:
            dt = datetime.datetime.strptime(s, fmt)
            break
        except ValueError:
            continue
    else:
        raise ValueError(f"시각 형식 오류: {s!r} (예: '2026-06-16 10:30')")
    # KST(UTC+9) 로 입력된 naive 시각 → UTC epoch
    return calendar.timegm(dt.timetuple()) - 9 * 3600


def send(ser: serial.Serial, epoch: int) -> None:
    ser.write(build_time(epoch))
    ser.flush()
    kst = time.gmtime(epoch + 9 * 3600)
    print(f"→ 송신 epoch={epoch}  KST={time.strftime('%Y-%m-%d %H:%M:%S', kst)}")


def main():
    args = [a for a in sys.argv[1:]]
    loop = "--loop" in args
    args = [a for a in args if a != "--loop"]
    fixed = args[0] if args else None

    try:
        ser = serial.Serial(SERIAL_PORT, BAUD_RATE, timeout=1)
    except Exception as e:
        print(f"포트 오류({SERIAL_PORT}): {e}")
        sys.exit(1)
    print(f"연결: {SERIAL_PORT} @ {BAUD_RATE}baud")

    try:
        if fixed:                                   # 특정 시각 1회(테스트)
            send(ser, kst_to_epoch(fixed))
        elif loop:                                  # 매시 정각 반복
            print("매시 정각마다 현재 시각 송신 (Ctrl+C 종료)")
            while True:
                send(ser, int(time.time()))
                now = time.time()
                time.sleep(3600 - (now % 3600))     # 다음 정각까지
        else:                                       # 현재 시각 1회
            send(ser, int(time.time()))
    except KeyboardInterrupt:
        print("\n종료")
    finally:
        ser.close()


if __name__ == "__main__":
    main()
