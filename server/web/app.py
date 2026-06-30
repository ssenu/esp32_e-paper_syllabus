"""ESP32 e-Paper 관리 웹앱 백엔드 (FastAPI).

실행(server/ 디렉토리에서):
  uv run --with fastapi --with "uvicorn[standard]" uvicorn web.app:app --reload --host 0.0.0.0

HTTPS(폰 Web Bluetooth용, P4):
  ... uvicorn web.app:app --host 0.0.0.0 --ssl-keyfile key.pem --ssl-certfile cert.pem
"""
from __future__ import annotations

import asyncio
import datetime
import time as _time
from contextlib import asynccontextmanager
from pathlib import Path

from fastapi import FastAPI, HTTPException
from fastapi.middleware.cors import CORSMiddleware
from fastapi.staticfiles import StaticFiles

from . import lora
from . import protocol as P
from . import store
from .routers import devices, reservations, schedules, send


def _purge_past() -> None:
    """지난 예약(date<오늘) / 시험기간(date_end<오늘) 삭제."""
    today = datetime.date.today().isoformat()
    rv = store.load_reservations()
    rv2 = [r for r in rv if (r.get("date") or "") >= today]
    if len(rv2) != len(rv):
        store.save_reservations(rv2)
        print(f"[PURGE] 지난 예약 {len(rv) - len(rv2)}건 삭제")
    ex = store.load_exam_periods()
    ex2 = [e for e in ex if (e.get("date_end") or "") >= today]
    if len(ex2) != len(ex):
        store.save_exam_periods(ex2)
        print(f"[PURGE] 지난 시험기간 {len(ex) - len(ex2)}건 삭제")


async def _purge_loop():
    """매 자정에 지난 예약/시험기간 정리."""
    while True:
        now = _time.time()
        await asyncio.sleep(86400 - (now % 86400) + 1)   # 다음 자정 직후
        try:
            _purge_past()
        except Exception as e:                            # noqa: BLE001
            print(f"[PURGE] 오류: {e}")


async def _time_broadcast_loop():
    """부팅 직후 1회 + 매시 정각에 시간 브로드캐스트(ESP 시계 동기)."""
    while True:
        try:
            await asyncio.to_thread(lora.broadcast, P.build_time(int(_time.time())))
            print(f"[TIME] broadcast epoch={int(_time.time())}")
        except lora.LoraUnavailable as e:
            print(f"[TIME] LoRa 불가 — 방송 건너뜀: {e}")
        except Exception as e:                       # noqa: BLE001
            print(f"[TIME] 방송 오류: {e}")
        now = _time.time()
        await asyncio.sleep(3600 - (now % 3600))     # 다음 정각까지


@asynccontextmanager
async def lifespan(app: FastAPI):
    try:
        _purge_past()                                    # 부팅 시 1회 정리
    except Exception as e:                                # noqa: BLE001
        print(f"[PURGE] 부팅 정리 오류: {e}")
    task = asyncio.create_task(_time_broadcast_loop())
    purge = asyncio.create_task(_purge_loop())
    try:
        yield
    finally:
        task.cancel()
        purge.cancel()


app = FastAPI(title="ePaper 관리 웹앱", version="0.1.0", lifespan=lifespan)

# 개발 중 Vite(예: 5173)에서 호출 허용. 운영은 동일 오리진 정적 서빙이라 무해.
app.add_middleware(
    CORSMiddleware,
    allow_origins=["*"],
    allow_methods=["*"],
    allow_headers=["*"],
)

app.include_router(devices.router)
app.include_router(schedules.router)
app.include_router(send.router)
app.include_router(reservations.router)


@app.get("/api/health")
def health() -> dict:
    return {"ok": True}


@app.post("/api/time/broadcast")
def time_broadcast() -> dict:
    """수동 시간 브로드캐스트(테스트/즉시 동기)."""
    epoch = int(_time.time())
    try:
        lora.broadcast(P.build_time(epoch))
    except lora.LoraUnavailable as e:
        raise HTTPException(503, f"LoRa 포트 사용 불가({lora.PORT}): {e}")
    return {"ok": True, "epoch": epoch}


# 빌드된 SPA(server/web/frontend/dist) 가 있으면 정적 서빙
_DIST = Path(__file__).parent / "frontend" / "dist"
if _DIST.exists():
    app.mount("/", StaticFiles(directory=str(_DIST), html=True), name="spa")
