"""일회성 예약(수업·휴강·시험·특강·빈강의실) + 시험기간 설정 CRUD."""
from __future__ import annotations

import datetime
import re
import uuid

from fastapi import APIRouter, HTTPException, Query

from .. import store
from ..models import ExamPeriodCreate, Reservation, ReservationCreate

router = APIRouter(prefix="/api", tags=["reservations"])

_TIME = re.compile(r"^\d{2}:\d{2}$")


def _new_id() -> str:
    return uuid.uuid4().hex[:8]


def _valid_date(s: str) -> bool:
    try:
        datetime.date.fromisoformat(s)
        return True
    except (ValueError, TypeError):
        return False


# ─── 예약 리스트 ────────────────────────────────────────────
@router.get("/reservations")
def list_reservations(ids: str = Query("", description="콤마구분 디바이스 ID")) -> list[dict]:
    id_list = [s for s in ids.split(",") if s]
    return store.reservations_for(id_list)


@router.post("/reservations")
def create_reservations(req: ReservationCreate) -> dict:
    """선택 호수 일괄 생성(룸마다 1건). 같은 룸·날짜·시간 예약은 중복 생성 안 함."""
    if not req.rooms:
        raise HTTPException(400, "rooms 가 비어 있습니다.")
    if not _valid_date(req.date):
        raise HTTPException(400, f"날짜 형식 오류: {req.date}")
    if not _TIME.match(req.start) or not _TIME.match(req.end):
        raise HTTPException(400, "시간 형식은 HH:MM 입니다.")
    if req.start >= req.end:
        raise HTTPException(400, "시작이 종료보다 빠르지 않습니다.")
    items = store.load_reservations()
    seen = {(r.get("room"), r.get("date"), r.get("start"), r.get("end")) for r in items}
    created, skipped = [], []
    for room in req.rooms:
        key = (room, req.date, req.start, req.end)
        if key in seen:
            skipped.append(room)
            continue
        r = {"id": _new_id(), "room": room, "date": req.date,
             "start": req.start, "end": req.end, "subject": req.subject,
             "professor": req.professor, "type": req.type}
        items.append(r)
        seen.add(key)
        created.append({**r, "day": store.day_of(r["date"])})
    store.save_reservations(items)
    return {"created": created, "skipped": skipped}


@router.put("/reservations/{res_id}")
def update_reservation(res_id: str, r: Reservation) -> dict:
    items = store.load_reservations()
    for i, it in enumerate(items):
        if it.get("id") == res_id:
            items[i] = {**r.model_dump(), "id": res_id}
            store.save_reservations(items)
            return {**items[i], "day": store.day_of(items[i]["date"])}
    raise HTTPException(404, f"예약 없음: {res_id}")


@router.delete("/reservations/{res_id}")
def delete_reservation(res_id: str) -> dict:
    items = store.load_reservations()
    new = [it for it in items if it.get("id") != res_id]
    if len(new) == len(items):
        raise HTTPException(404, f"예약 없음: {res_id}")
    store.save_reservations(new)
    return {"deleted": res_id}


# ─── 시험기간 ───────────────────────────────────────────────
@router.get("/exam-periods")
def list_exam_periods(ids: str = Query("")) -> list[dict]:
    id_list = [s for s in ids.split(",") if s]
    return store.exam_periods_grouped(id_list)


@router.post("/exam-periods")
def create_exam_periods(req: ExamPeriodCreate) -> dict:
    """선택 호수에 동일 기간 일괄 생성. 같은 룸·기간은 중복 생성 안 함."""
    if not req.rooms:
        raise HTTPException(400, "rooms 가 비어 있습니다.")
    if not _valid_date(req.date_start) or not _valid_date(req.date_end):
        raise HTTPException(400, "날짜 형식 오류")
    if req.date_end < req.date_start:
        raise HTTPException(400, "종료일이 시작일보다 빠릅니다.")
    items = store.load_exam_periods()
    seen = {(e.get("room"), e.get("date_start"), e.get("date_end")) for e in items}
    added, skipped = 0, []
    for room in req.rooms:
        key = (room, req.date_start, req.date_end)
        if key in seen:
            skipped.append(room)
            continue
        items.append({"id": _new_id(), "room": room,
                      "date_start": req.date_start, "date_end": req.date_end})
        seen.add(key)
        added += 1
    store.save_exam_periods(items)
    return {"ok": True, "added": added, "skipped": skipped}


@router.delete("/exam-periods/{exam_id}")
def delete_exam_period(exam_id: str) -> dict:
    items = store.load_exam_periods()
    new = [it for it in items if it.get("id") != exam_id]
    if len(new) == len(items):
        raise HTTPException(404, f"시험기간 없음: {exam_id}")
    store.save_exam_periods(new)
    return {"deleted": exam_id}
