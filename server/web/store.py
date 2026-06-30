"""서버 JSON 저장소 — scheduler.json / schedules/<id>.json / reservations.json.

펌웨어 SPIFFS 업로드용 data/schedule.json 과는 분리. 여기는 웹이 관리하는
다중 디바이스 마스터 데이터.
"""
from __future__ import annotations

import datetime
import json
import threading
from pathlib import Path

DATA      = Path(__file__).parent / "data"
SCHEDULES = DATA / "schedules"
SCHEDULER = DATA / "scheduler.json"
RESERV    = DATA / "reservations.json"
EXAMS     = DATA / "exam_periods.json"

DAYS = ["월", "화", "수", "목", "금", "토", "일"]   # Mon..Sun (weekday() 0..6)


def day_of(date_str: str) -> str:
    """'2026-06-16' → '화' (요일 파생). 형식 오류 시 빈 문자열."""
    try:
        d = datetime.date.fromisoformat(date_str)
        return DAYS[d.weekday()]
    except (ValueError, TypeError):
        return ""

_lock = threading.Lock()


def _read(path: Path, default):
    if not path.exists():
        return default
    with path.open(encoding="utf-8") as f:
        return json.load(f)


def _write(path: Path, data) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    with path.open("w", encoding="utf-8") as f:
        json.dump(data, f, ensure_ascii=False, indent=2)


# ─── 디바이스 레지스트리 (scheduler.json) ───────────────────
def load_devices() -> list[dict]:
    return _read(SCHEDULER, {"devices": []}).get("devices", [])


def save_devices(devices: list[dict]) -> None:
    with _lock:
        _write(SCHEDULER, {"devices": devices})


# ─── 룸별 주간 시간표 (schedules/<id>.json) ─────────────────
def load_schedule(device_id: str) -> dict:
    doc = _read(SCHEDULES / f"{device_id}.json", None)
    if doc is None:
        # 빈 시간표 기본 골격
        return {"room": device_id, "schedule": {d: [] for d in DAYS}}
    return doc


def save_schedule(device_id: str, doc: dict) -> None:
    with _lock:
        _write(SCHEDULES / f"{device_id}.json", doc)


def delete_schedule(device_id: str) -> None:
    """장치 삭제 시 연결된 시간표 파일도 정리(고아 방지)."""
    with _lock:
        p = SCHEDULES / f"{device_id}.json"
        if p.exists():
            p.unlink()


def flatten_slots(ids: list[str]) -> list[dict]:
    """선택 룸들의 슬롯을 테이블용 평면 행 리스트로. 각 행에 room/day 태그."""
    rows: list[dict] = []
    for did in ids:
        doc = load_schedule(did)
        sched = doc.get("schedule", {})
        for day in DAYS:
            for slot in sched.get(day, []):
                rows.append({
                    "room": did,
                    "day": day,
                    "start": slot.get("start", ""),
                    "end": slot.get("end", ""),
                    "subject": slot.get("subject", ""),
                    "professor": slot.get("professor", ""),
                    "type": slot.get("type", "수업"),
                })
    return rows


# ─── 일회성 예약 (reservations.json) ────────────────────────
def load_reservations() -> list[dict]:
    return _read(RESERV, [])


def save_reservations(items: list[dict]) -> None:
    with _lock:
        _write(RESERV, items)


def reservations_for(ids: list[str]) -> list[dict]:
    """선택 룸들의 예약을 평면 행으로(요일 파생 포함)."""
    idset = set(ids)
    rows = []
    for r in load_reservations():
        if r.get("room") in idset:
            rows.append({**r, "day": day_of(r.get("date", ""))})
    return rows


# ─── 시험기간 (exam_periods.json) ───────────────────────────
def load_exam_periods() -> list[dict]:
    return _read(EXAMS, [])


def save_exam_periods(items: list[dict]) -> None:
    with _lock:
        _write(EXAMS, items)


def exam_periods_grouped(ids: list[str]) -> list[dict]:
    """선택 룸들의 시험기간을 같은 (시작,종료) 기간끼리 묶어 반환.
    [{date_start, date_end, rooms:[...], ids:[...]}] (기간 시작일순)."""
    idset = set(ids)
    groups: dict[tuple, dict] = {}
    for e in load_exam_periods():
        if e.get("room") not in idset:
            continue
        key = (e.get("date_start", ""), e.get("date_end", ""))
        g = groups.setdefault(key, {"date_start": key[0], "date_end": key[1],
                                    "rooms": [], "ids": []})
        g["rooms"].append(e.get("room"))
        g["ids"].append(e.get("id"))
    out = list(groups.values())
    for g in out:
        g["rooms"].sort()
    out.sort(key=lambda g: (g["date_start"], g["date_end"]))
    return out
