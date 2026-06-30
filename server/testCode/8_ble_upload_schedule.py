#!/usr/bin/env python3
"""
설정모드 ESP에 BLE로 schedule.json 업로드 (검증용 PC 업로더)

프로토콜 (SCHED 특성 e9a40004-..., WRITE+NOTIFY):
  BEGIN [0x01][len_H][len_L]   전체 길이 선언
  DATA  [0x02][bytes...]       누적 전송, received>=expected 시 ESP가 자동 커밋
  결과 노티 1B: 0x00 ok / 0x01 bad json / 0x02 too big / 0x03 len mismatch / 0x04 begin-ack

실행:
  uv run --with bleak server/testCode/8_ble_upload_schedule.py [json_path]
  (기본 json_path = data/schedule.json)
"""

import asyncio
import sys
from pathlib import Path

from bleak import BleakClient, BleakScanner

SCHED_UUID   = "e9a40004-3c5b-4e6a-9f2d-1a7b8c0d2e4f"
NAME_PREFIX  = "ePaper-"

OP_BEGIN = 0x01
OP_DATA  = 0x02

RESULT = {
    0x00: "OK (시간표 저장 완료)",
    0x01: "bad json (파싱 실패)",
    0x02: "too big / 잘못된 길이",
    0x03: "len mismatch",
    0x04: "begin-ack",
}


async def main():
    json_path = Path(sys.argv[1]) if len(sys.argv) > 1 else \
        Path(__file__).resolve().parents[2] / "data" / "schedule.json"
    data = json_path.read_bytes()
    print(f"업로드 파일: {json_path}  ({len(data)} bytes)")

    print("ePaper-* 설정모드 기기 검색 중...")
    dev = await BleakScanner.find_device_by_filter(
        lambda d, ad: (d.name or "").startswith(NAME_PREFIX), timeout=15.0)
    if not dev:
        print("기기를 찾지 못했습니다. ESP가 설정모드(버튼)인지 확인하세요.")
        sys.exit(1)
    print(f"발견: {dev.name} [{dev.address}]")

    done = asyncio.Event()
    result_code = {"v": None}

    def on_notify(_, payload: bytearray):
        code = payload[0] if payload else -1
        print(f"  ← 노티 0x{code:02X}  {RESULT.get(code, '?')}")
        if code in (0x00, 0x01, 0x02, 0x03):
            result_code["v"] = code
            done.set()

    async with BleakClient(dev) as client:
        print(f"연결됨. MTU={client.mtu_size}")
        await client.start_notify(SCHED_UUID, on_notify)

        # BEGIN
        n = len(data)
        await client.write_gatt_char(
            SCHED_UUID, bytes([OP_BEGIN, (n >> 8) & 0xFF, n & 0xFF]), response=True)

        # DATA — MTU에서 ATT 헤더(3) + opcode(1) 제외
        chunk = max(1, client.mtu_size - 4)
        for i in range(0, n, chunk):
            await client.write_gatt_char(
                SCHED_UUID, bytes([OP_DATA]) + data[i:i + chunk], response=True)
            print(f"  → DATA {i}~{min(i + chunk, n)} / {n}")

        try:
            await asyncio.wait_for(done.wait(), timeout=10.0)
        except asyncio.TimeoutError:
            print("결과 노티 타임아웃")
            sys.exit(1)

    sys.exit(0 if result_code["v"] == 0x00 else 2)


if __name__ == "__main__":
    asyncio.run(main())
