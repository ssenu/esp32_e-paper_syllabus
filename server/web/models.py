"""pydantic 스키마 — API 요청/응답."""
from __future__ import annotations

from pydantic import BaseModel


class Device(BaseModel):
    id: str            # "E803"
    building: str      # "E"
    floor: int         # 8
    room: int          # 803
    name: str = ""     # 표시 이름
    unit: int = 1      # 초기설정 시 이 기기의 유닛(앞1/뒤2). 등록 시 units에 합쳐짐
    units: list[int] = [1]   # 이 호수에 존재하는 유닛 목록(전송 대상)


class Slot(BaseModel):
    start: str         # "09:00"
    end: str           # "12:00"
    subject: str = ""
    professor: str = ""
    type: str = "수업"


class SlotRow(Slot):
    """테이블용 평면 행 — 슬롯 + 출처(room/day)."""
    room: str          # "E803"
    day: str           # "화"


class Reservation(BaseModel):
    id: str = ""
    room: str = ""
    date: str          # "2026-06-15" (일회성)
    start: str
    end: str
    subject: str = ""
    professor: str = ""
    type: str = "휴강"  # 시험 / 휴강 / 특강 / 빈강의실


class ReservationCreate(BaseModel):
    """예약 생성(선택 호수 일괄). rooms 비면 단일은 room 사용."""
    rooms: list[str]
    date: str
    start: str
    end: str
    subject: str = ""
    professor: str = ""
    type: str = "휴강"


class ExamPeriod(BaseModel):
    id: str = ""
    room: str = ""
    date_start: str    # "2026-08-01"
    date_end: str      # "2026-08-08"


class ExamPeriodCreate(BaseModel):
    rooms: list[str]
    date_start: str
    date_end: str


class SendRequest(BaseModel):
    ids: list[str]
    mode: str = "patch"   # "patch" | "full"


class SendOp(BaseModel):
    """전송할 단일 변경(changeset 항목)."""
    room: str                  # "E803"
    kind: str                  # "set" | "del" | "clear"
    day: str                   # "화"
    start: str = ""            # "09:00" (set/del)
    end: str = ""
    subject: str = ""
    professor: str = ""
    type: str = "수업"


class SendOpsRequest(BaseModel):
    ops: list[SendOp]
    dry_run: bool = False      # true 면 프레임 hex만 반환(HW 없이 검증)
