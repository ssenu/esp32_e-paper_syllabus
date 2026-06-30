"""LoRa 전송 — changeset(ops)을 슬롯 패치로 ESP에 송신.

프레임(라우팅 제외 inner)이 29B 이하면 단일 패치, 초과하면(한글 과목 등) 청크 분할.
링크 단일 전송 한계 ≈ 29B 때문에 한글 패치는 BEGIN+DATA 청크로 보낸다.
"""
from __future__ import annotations

import json
import threading

from fastapi import APIRouter, HTTPException
from pydantic import BaseModel

from .. import lora
from .. import protocol as P
from .. import store
from ..models import SendOpsRequest


class IdsRequest(BaseModel):
    ids: list[str]
    dry_run: bool = False

router = APIRouter(prefix="/api/send", tags=["send"])

SINGLE_MAX = 29   # inner 프레임 ≤ 29B → 단일 전송, 초과 → 청크

_txn = 0
_txn_lock = threading.Lock()


def _next_txn() -> int:
    global _txn
    with _txn_lock:
        _txn = (_txn + 1) & 0xFF
        return _txn


def _units_for(room: str) -> list[int]:
    """해당 호수에 존재하는 유닛 목록(앞1/뒤2 …). 미등록/미지정이면 [1]."""
    for d in store.load_devices():
        if d.get("id") == room:
            u = d.get("units") or [1]
            return sorted({int(x) for x in u}) or [1]
    return [1]


def _inner_for(op, txn: int, unit: int) -> bytes:
    if op.kind == "set":
        return P.patch_inner_set(op.room, txn, op.day, op.start, op.end,
                                 op.subject, op.professor, op.type, unit)
    if op.kind == "del":
        return P.patch_inner_del(op.room, txn, op.day, op.start, unit)
    if op.kind == "clear":
        return P.patch_inner_clear(op.room, txn, op.day, unit)
    raise HTTPException(400, f"알 수 없는 op.kind: {op.kind}")


@router.post("")
def send(req: SendOpsRequest) -> dict:
    if not req.ops:
        raise HTTPException(400, "ops 가 비어 있습니다.")

    plans: list[dict] = []
    for op in req.ops:
        for unit in _units_for(op.room):          # 같은 호수 유닛마다 개별 전송(ACK 충돌 방지)
            txn = _next_txn()
            try:
                inner = _inner_for(op, txn, unit)
            except ValueError as e:
                raise HTTPException(400, str(e))
            chunked = len(inner) > SINGLE_MAX
            entry = {"op": op.model_dump(), "unit": unit, "txn": txn,
                     "inner_len": len(inner), "chunked": chunked}
            if chunked:
                chunks = P.chunk_inner(inner)
                entry["frames"] = [P.build_begin(op.room, txn, len(inner), len(chunks), 0, unit).hex()] + \
                                  [P.build_data(txn, s, c).hex() for s, c in enumerate(chunks)]
                entry["n_chunks"] = len(chunks)
            else:
                entry["frames"] = [(P.routing_header() + inner).hex()]
            entry["_inner"] = inner
            plans.append(entry)

    if req.dry_run:
        for e in plans:
            e.pop("_inner", None)
        return {"dry_run": True, "sent": plans}

    try:
        with lora._lock:
            ser = lora.open_serial()
            try:
                for e in plans:
                    op = e["op"]
                    if e["chunked"]:
                        e["result"] = lora.send_chunked(ser, op["room"], e["txn"], e["_inner"], 0, e["unit"])
                    else:
                        e["result"] = lora.send_frame(
                            ser, P.routing_header() + e["_inner"], e["txn"])
            finally:
                ser.close()
    except lora.LoraUnavailable as ex:
        raise HTTPException(503, f"LoRa 포트 사용 불가({lora.PORT}): {ex}")

    for e in plans:
        e.pop("_inner", None)
    ok = all(e["result"].get("ok") for e in plans)
    return {"dry_run": False, "ok": ok, "sent": plans}


# ─── 예약 / 시험기간 전송 (룸별 전체 파일을 청크로) ──────────
def _reservations_payload(room: str) -> bytes:
    items = [{"date": r["date"], "start": r["start"], "end": r["end"],
              "subject": r.get("subject", ""), "professor": r.get("professor", ""),
              "type": r["type"]}
             for r in store.load_reservations() if r.get("room") == room]
    return json.dumps(items, ensure_ascii=False).encode("utf-8")


def _exams_payload(room: str) -> bytes:
    items = [{"date_start": e["date_start"], "date_end": e["date_end"]}
             for e in store.load_exam_periods() if e.get("room") == room]
    return json.dumps(items, ensure_ascii=False).encode("utf-8")


def _send_files(ids: list[str], kind: int, payload_fn, dry_run: bool) -> dict:
    if not ids:
        raise HTTPException(400, "ids 가 비어 있습니다.")
    plans = []
    for room in ids:
        payload = payload_fn(room)
        for unit in _units_for(room):             # 유닛마다 개별 전송(ACK 충돌 방지)
            txn = _next_txn()
            chunks = P.chunk_inner(payload)
            entry = {"room": room, "unit": unit, "txn": txn, "kind": kind,
                     "len": len(payload), "n_chunks": len(chunks),
                     "frames": [P.build_begin(room, txn, len(payload), len(chunks), kind, unit).hex()]
                               + [P.build_data(txn, s, c).hex() for s, c in enumerate(chunks)],
                     "_payload": payload}
            plans.append(entry)

    if dry_run:
        for e in plans:
            e.pop("_payload", None)
        return {"dry_run": True, "sent": plans}

    try:
        with lora._lock:
            ser = lora.open_serial()
            try:
                for e in plans:
                    e["result"] = lora.send_chunked(ser, e["room"], e["txn"],
                                                    e["_payload"], kind, e["unit"])
            finally:
                ser.close()
    except lora.LoraUnavailable as ex:
        raise HTTPException(503, f"LoRa 포트 사용 불가({lora.PORT}): {ex}")

    for e in plans:
        e.pop("_payload", None)
    ok = all(e["result"].get("ok") for e in plans)
    return {"dry_run": False, "ok": ok, "sent": plans}


@router.post("/reservations")
def send_reservations(req: IdsRequest) -> dict:
    return _send_files(req.ids, 1, _reservations_payload, req.dry_run)


@router.post("/exams")
def send_exams(req: IdsRequest) -> dict:
    return _send_files(req.ids, 2, _exams_payload, req.dry_run)
