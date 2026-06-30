"""
Waveshare SX1262 LoRa HAT 설정 도구

사용법:
  1. HAT을 설정 모드로 전환: M0=GND(유지), M1 점퍼 제거
  2. USB로 PC에 연결
  3. 실행: uv run config_hat.py <COM포트>
     예: uv run config_hat.py COM4
         uv run config_hat.py COM5
"""

import sys
import serial
import time

# ─── 목표 설정값 (두 HAT 모두 동일하게 적용) ────────────────────────────────
TARGET_ADDR      = 0       # 장치 주소 (0~65535)
TARGET_NET_ID    = 0       # 네트워크 ID
TARGET_FREQ      = 868     # MHz (868M 모델)
TARGET_AIR_SPEED = 2400    # bps (공중 전송 속도)
TARGET_UART_BAUD = 9600     # UART 보드레이트
TARGET_POWER     = 22      # dBm 출력 파워
TARGET_BUFFER    = 240     # bytes 버퍼 크기
# ─────────────────────────────────────────────────────────────────────────────

UART_BAUD_MAP = {1200:0x00,2400:0x20,4800:0x40,9600:0x60,
                 19200:0x80,38400:0xA0,57600:0xC0,115200:0xE0}
AIR_SPEED_MAP = {300:0x00,1200:0x01,2400:0x02,4800:0x03,
                 9600:0x04,19200:0x05,38400:0x06,62500:0x07}
BUFFER_MAP    = {32:0x00,64:0x40,128:0x80,240:0xC0}
POWER_MAP     = {22:0x00,17:0x01,13:0x02,10:0x03}

START_FREQ = 850 if TARGET_FREQ > 850 else 410

def build_config():
    freq_offset = TARGET_FREQ - START_FREQ
    speed_byte  = UART_BAUD_MAP[TARGET_UART_BAUD] | AIR_SPEED_MAP[TARGET_AIR_SPEED]
    opt1        = BUFFER_MAP[TARGET_BUFFER] | POWER_MAP[TARGET_POWER] | 0x20
    opt2        = 0x43  # RSSI 비활성

    return bytes([
        0xC0, 0x00, 0x09,                    # 쓰기 명령
        TARGET_ADDR >> 8,                    # 주소 상위
        TARGET_ADDR & 0xFF,                  # 주소 하위
        TARGET_NET_ID,                       # 네트워크 ID
        speed_byte,                          # UART + 공중 속도
        opt1,                                # 버퍼 + 파워
        freq_offset,                         # 주파수 오프셋
        opt2,                                # 옵션
        0x00, 0x00,                          # 암호화 없음
    ])

def read_config(ser):
    ser.flushInput()
    ser.write(bytes([0xC1, 0x00, 0x09]))  # 읽기 명령
    time.sleep(0.3)
    resp = ser.read(ser.in_waiting)
    return resp

def parse_config(data):
    if len(data) < 12 or data[0] != 0xC1:
        return None
    addr  = (data[3] << 8) | data[4]
    netid = data[5]
    speed = data[6]
    uart  = {v:k for k,v in UART_BAUD_MAP.items()}.get(speed & 0xE0, '?')
    air   = {v:k for k,v in AIR_SPEED_MAP.items()}.get(speed & 0x07, '?')
    freq  = data[8] + START_FREQ
    return {
        'addr': addr, 'net_id': netid,
        'uart_baud': uart, 'air_speed': air, 'freq': freq
    }

def main():
    if len(sys.argv) < 2:
        print(__doc__)
        sys.exit(1)

    port = sys.argv[1]
    print(f"\n{'='*50}")
    print(f"HAT 설정 도구 — {port}")
    print(f"{'='*50}")
    print("※ HAT이 설정 모드인지 확인하세요")
    print("  → M0=GND(점퍼 유지), M1 점퍼 제거\n")

    ser = serial.Serial(port, 9600, timeout=2)
    time.sleep(0.5)

    # 현재 설정 읽기
    print("[1] 현재 설정 읽는 중...")
    resp = read_config(ser)
    if resp:
        print(f"  Raw: {resp.hex(' ')}")
        cfg = parse_config(resp)
        if cfg:
            print(f"  주소:      {cfg['addr']}")
            print(f"  네트워크:  {cfg['net_id']}")
            print(f"  UART:      {cfg['uart_baud']} baud")
            print(f"  공중속도:  {cfg['air_speed']} bps")
            print(f"  주파수:    {cfg['freq']} MHz")
        else:
            print("  ※ 응답 파싱 실패. HAT이 설정 모드가 맞는지 확인하세요")
            ser.close()
            sys.exit(1)
    else:
        print("  ※ 응답 없음. 설정 모드로 전환됐는지 확인하세요")
        ser.close()
        sys.exit(1)

    # 목표 설정 쓰기
    cmd = build_config()
    print(f"\n[2] 새 설정 적용 중...")
    print(f"  주소:      {TARGET_ADDR}")
    print(f"  네트워크:  {TARGET_NET_ID}")
    print(f"  UART:      {TARGET_UART_BAUD} baud")
    print(f"  공중속도:  {TARGET_AIR_SPEED} bps")
    print(f"  주파수:    {TARGET_FREQ} MHz")
    print(f"  Command:   {cmd.hex(' ')}")

    ser.flushInput()
    ser.write(cmd)
    time.sleep(0.3)
    resp2 = ser.read(ser.in_waiting)
    if resp2 and resp2[0] == 0xC1:
        print("  ✓ 설정 완료!")
    else:
        print(f"  ※ 응답: {resp2.hex(' ') if resp2 else '없음'}")

    # 검증
    print("\n[3] 설정 검증 중...")
    resp3 = read_config(ser)
    cfg3 = parse_config(resp3)
    if cfg3:
        ok = (cfg3['freq'] == TARGET_FREQ and
              cfg3['air_speed'] == TARGET_AIR_SPEED and
              cfg3['uart_baud'] == TARGET_UART_BAUD)
        status = "✓ 설정 일치" if ok else "✗ 설정 불일치"
        print(f"  주파수: {cfg3['freq']} MHz — {status}")
        print(f"  공중속도: {cfg3['air_speed']} bps")
        print(f"  UART: {cfg3['uart_baud']} baud")

    ser.close()
    print(f"\n완료! M1 점퍼를 다시 GND에 연결하면 전송 모드로 복귀합니다.")

if __name__ == "__main__":
    main()
