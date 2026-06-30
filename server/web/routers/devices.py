"""ESP 디바이스 레지스트리 (scheduler.json) — 트리 소스."""
from __future__ import annotations

from fastapi import APIRouter, HTTPException

from .. import store
from ..models import Device

router = APIRouter(prefix="/api/devices", tags=["devices"])


@router.get("")
def list_devices() -> list[dict]:
    return store.load_devices()


@router.get("/tree")
def device_tree() -> list[dict]:
    """건물 → 층 → 호 중첩 트리 (프론트 체크박스 트리용)."""
    devices = store.load_devices()
    buildings: dict[str, dict] = {}
    for d in devices:
        b = buildings.setdefault(d["building"], {})
        floor = b.setdefault(d["floor"], [])
        floor.append(d)
    out = []
    for bname in sorted(buildings):
        floors = []
        for fnum in sorted(buildings[bname]):
            rooms = sorted(buildings[bname][fnum], key=lambda x: x["room"])
            floors.append({"floor": fnum, "rooms": rooms})
        out.append({"building": bname, "floors": floors})
    return out


@router.post("")
def add_device(device: Device) -> dict:
    """초기설정 등록(업서트). 같은 id면 유닛을 units에 합친다(앞문/뒷문 2대 지원)."""
    devices = store.load_devices()
    unit = device.unit or 1
    for d in devices:
        if d["id"] == device.id:
            existing = set(d.get("units") or [d.get("unit", 1)])
            d["units"] = sorted(existing | {unit})
            d["building"] = device.building
            d["floor"] = device.floor
            d["room"] = device.room
            if device.name:
                d["name"] = device.name
            store.save_devices(devices)
            return d
    new = device.model_dump()
    new["units"] = [unit]
    new.pop("unit", None)
    devices.append(new)
    store.save_devices(devices)
    return new


@router.put("/{device_id}")
def update_device(device_id: str, device: Device) -> dict:
    devices = store.load_devices()
    for i, d in enumerate(devices):
        if d["id"] == device_id:
            devices[i] = device.model_dump()
            store.save_devices(devices)
            return device.model_dump()
    raise HTTPException(404, f"없음: {device_id}")


@router.delete("/{device_id}")
def delete_device(device_id: str) -> dict:
    devices = store.load_devices()
    new = [d for d in devices if d["id"] != device_id]
    if len(new) == len(devices):
        raise HTTPException(404, f"없음: {device_id}")
    store.save_devices(new)
    store.delete_schedule(device_id)        # 고아 시간표 파일 정리
    return {"deleted": device_id}
