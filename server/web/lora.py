"""LoRa HAT(COM4) 송신 + ESP ACK 청취. protocol.py 프레임을 그대로 흘린다.

ESP 는 슬롯 패치를 받으면 ~7초 e-Paper 재렌더 동안 다음 패킷을 못 받는다.
그 구간은 ACK 미수신 → 재전송으로 흡수한다(ACK 는 렌더 *전*에 오므로 첫 패킷은 즉시 ACK).
"""
from __future__ import annotations

import os
import threading
import time

import serial

from . import protocol as P

PORT     = os.environ.get("LORA_PORT", "COM4")
BAUD     = int(os.environ.get("LORA_BAUD", "9600"))
ACK_WAIT = 2.5    # ACK 대기(초)
RETRIES  = 5      # 트랜잭션당 최대 송신 횟수 (~12s, 7s 렌더 커버)
GAP      = 0.3    # 패킷 간 간격(초)

_lock = threading.Lock()   # COM4 동시 송신 직렬화


class LoraUnavailable(Exception):
    """시리얼 포트를 열 수 없음(HAT 미연결 등)."""


def open_serial() -> serial.Serial:
    try:
        return serial.Serial(PORT, BAUD, timeout=0.1)
    except Exception as e:                      # noqa: BLE001
        raise LoraUnavailable(f"{PORT}: {e}") from e


def _read_ack(ser: serial.Serial, txn: int):
    """ACK_WAIT 동안 [CMD_ACK ...8B] 프레임에서 txn 일치 ACK 탐색."""
    deadline = time.time() + ACK_WAIT
    buf = bytearray()
    while time.time() < deadline:
        chunk = ser.read(ser.in_waiting or 1)
        if chunk:
            buf += chunk
            while len(buf) >= 8:
                if buf[0] != P.CMD_ACK:
                    buf.pop(0)
                    continue
                ack = P.parse_ack(bytes(buf[:8]))
                del buf[:8]
                if ack and ack["txn"] == txn:
                    return ack
        else:
            time.sleep(0.02)
    return None


def send_frame(ser: serial.Serial, frame: bytes, txn: int) -> dict:
    """단일 프레임 송신 + ACK. 결과 dict 반환."""
    for attempt in range(1, RETRIES + 1):
        ser.reset_input_buffer()
        ser.write(frame)
        ser.flush()
        ack = _read_ack(ser, txn)
        if ack is None:
            continue                            # 타임아웃 → 재전송
        ack["attempts"] = attempt
        if ack["status"] == 0x00:
            ack["ok"] = True
            return ack
        if ack["status"] == 0x01:               # bad-crc → 재전송 의미 있음
            continue
        ack["ok"] = False                       # bad-json 등은 재전송 무의미
        return ack
    return {"ok": False, "txn": txn, "status": None,
            "status_name": "timeout", "attempts": RETRIES}


def broadcast(frame: bytes) -> None:
    """ACK 없는 단발 브로드캐스트(시간 동기 등). COM4 점유는 _lock 으로 직렬화."""
    with _lock:
        ser = open_serial()
        try:
            ser.write(frame)
            ser.flush()
        finally:
            ser.close()


def _send_once(ser: serial.Serial, frame: bytes, txn: int):
    ser.reset_input_buffer()
    ser.write(frame)
    ser.flush()
    return _read_ack(ser, txn)


def send_chunked(ser: serial.Serial, room_id: str, txn: int, payload: bytes,
                 kind: int = 0, unit: int = 1) -> dict:
    """payload 를 BEGIN+DATA 청크로 stop-and-wait 송신.
    kind 0=완성 패치 프레임, 1=reservations.json, 2=exam_periods.json. unit=대상 유닛.
    각 단계 ACK 확인·재전송. 마지막 청크 후 ESP가 재조립→처리→완료 ACK."""
    chunks = P.chunk_inner(payload)
    n = len(chunks)

    # BEGIN → begin-ack
    begin = P.build_begin(room_id, txn, len(payload), n, kind, unit)
    for _ in range(RETRIES):
        ack = _send_once(ser, begin, txn)
        if ack is None:
            continue
        if ack["status"] == P.ACK_BEGIN:
            break
        if ack["status"] in (0x01, 0x02):          # crc/json 거부
            return {"ok": False, "stage": "begin", **ack}
    else:
        return {"ok": False, "stage": "begin", "txn": txn, "status_name": "timeout"}

    # DATA seq 0..n-1
    for seq, payload in enumerate(chunks):
        last = (seq == n - 1)
        frame = P.build_data(txn, seq, payload)
        for _ in range(RETRIES):
            ack = _send_once(ser, frame, txn)
            if ack is None:
                continue
            st = ack["status"]
            if last and st in (0x00, 0x01, 0x02):  # 완료 ACK
                ack["ok"] = (st == 0x00)
                ack["stage"] = "complete"
                return ack
            if not last and st == P.ACK_DATA and ack.get("detail") == seq:
                break                              # 다음 청크로
        else:
            return {"ok": False, "stage": f"data{seq}", "txn": txn, "status_name": "timeout"}

    return {"ok": False, "stage": "no-complete", "txn": txn, "status_name": "?"}


def send_frames(frames: list[tuple[int, bytes]]) -> list[dict]:
    """(txn, frame) 리스트를 COM4로 순차 송신. 포트 1회 개방·직렬화."""
    results: list[dict] = []
    with _lock:
        ser = open_serial()
        try:
            for i, (txn, frame) in enumerate(frames):
                results.append(send_frame(ser, frame, txn))
                if i + 1 < len(frames):
                    time.sleep(GAP)
        finally:
            ser.close()
    return results
