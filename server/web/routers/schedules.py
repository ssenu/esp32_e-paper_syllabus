"""룸별 주간 시간표 (schedules/<id>.json) + 평면 집계."""
from __future__ import annotations

from fastapi import APIRouter, HTTPException, Query

from .. import store
from ..models import Slot

router = APIRouter(prefix="/api/schedules", tags=["schedules"])


@router.get("")
def aggregate(ids: str = Query("", description="콤마구분 디바이스 ID")) -> list[dict]:
    """선택 룸들의 슬롯을 평면 테이블 행으로. ids 비면 빈 리스트."""
    id_list = [s for s in ids.split(",") if s]
    return store.flatten_slots(id_list)


@router.get("/{device_id}")
def get_schedule(device_id: str) -> dict:
    return store.load_schedule(device_id)


@router.put("/{device_id}")
def put_schedule(device_id: str, doc: dict) -> dict:
    store.save_schedule(device_id, doc)
    return doc


def _day_slots(doc: dict, day: str) -> list:
    return doc.setdefault("schedule", {}).setdefault(day, [])


@router.post("/{device_id}/slots")
def add_slot(device_id: str, day: str, slot: Slot) -> dict:
    """day 에 슬롯 추가(start 정렬 유지, 동일 start 는 교체)."""
    doc = store.load_schedule(device_id)
    slots = _day_slots(doc, day)
    slots = [s for s in slots if s.get("start") != slot.start]
    slots.append(slot.model_dump())
    slots.sort(key=lambda s: s.get("start", ""))
    doc["schedule"][day] = slots
    store.save_schedule(device_id, doc)
    return {"room": device_id, "day": day, **slot.model_dump()}


@router.delete("/{device_id}/slots")
def del_slot(device_id: str, day: str, start: str) -> dict:
    doc = store.load_schedule(device_id)
    slots = _day_slots(doc, day)
    new = [s for s in slots if s.get("start") != start]
    if len(new) == len(slots):
        raise HTTPException(404, f"슬롯 없음: {device_id} {day} {start}")
    doc["schedule"][day] = new
    store.save_schedule(device_id, doc)
    return {"deleted": {"room": device_id, "day": day, "start": start}}
