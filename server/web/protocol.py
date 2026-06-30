"""LoRa/BLE 프로토콜 단일 진실원 — 펌웨어 main.cpp 및 testCode 스크립트와 1:1.

여기 정의된 상수/프레임 빌더는 ESP `handleSchedPatch()` / BLE `SchedCallbacks` 와
바이트 단위로 일치해야 한다. (server/testCode/6_·8_·9_ 의 로직을 통합)
"""

# ─── LoRa 라우팅 (HAT 투명 UART) ────────────────────────────
DEST_ADDR   = 0xFFFF   # 브로드캐스트 (대상은 페이로드 bld/room으로 구분)
FREQ_OFFSET = 18       # 868 - 850

# ─── CMD 패밀리 (main.cpp 와 동일) ──────────────────────────
CMD_UPDATE      = 0x01   # [layout][day][hh][mm]
CMD_TIME        = 0x05   # 시간 브로드캐스트: [epoch_4B big-endian]
CMD_SCHED_PATCH = 0x02   # [len][bld][roomH][roomL][unit][txn][op][day]…[crc8]
CMD_SCHED_BEGIN = 0x03   # (2단계) 전체교체 시작 [unit][txn][kind][totalH][totalL][nChunks]
CMD_SCHED_DATA  = 0x04   # (2단계) 전체교체 청크 (unit 무관, txn 세션)
CMD_ACK         = 0x10   # ESP→서버 [bld][roomH][roomL][unit][txn][status][detail]

# ─── 슬롯 패치 op ───────────────────────────────────────────
OP_SET       = 1   # [day][sH][sM][eH][eM][type][subjLen][subj…][profLen][prof…]
OP_DEL       = 2   # [day][sH][sM]
OP_CLEAR_DAY = 3   # [day]

# ─── 매핑 ───────────────────────────────────────────────────
TYPE_MAP = {"수업": 1, "시험": 2}
TYPE_REV = {1: "수업", 2: "시험"}
DAY_MAP  = {"월": 1, "화": 2, "수": 3, "목": 4, "금": 5, "토": 6, "일": 7}
DAY_REV  = {v: k for k, v in DAY_MAP.items()}

ACK_OK    = 0x00
ACK_BEGIN = 0x04   # 청크 세션 시작 확인 (detail=nChunks)
ACK_DATA  = 0x05   # 청크 수신 확인 (detail=seq)
ACK_STATUS = {0x00: "OK", 0x01: "bad-crc", 0x02: "bad-json", 0x03: "missing",
              0x04: "begin-ack", 0x05: "data-ack"}

# 청크 페이로드 크기 (펌웨어 CHUNK_PAYLOAD 와 1:1). DATA 프레임 ≤ 29B 링크 한계.
CHUNK_PAYLOAD = 22


def crc8(data: bytes) -> int:
    """CRC-8/SMBus (poly 0x07, init 0x00) — ESP crc8() 와 동일."""
    c = 0
    for b in data:
        c ^= b
        for _ in range(8):
            c = ((c << 1) ^ 0x07) & 0xFF if (c & 0x80) else (c << 1) & 0xFF
    return c


def routing_header() -> bytes:
    return bytes([DEST_ADDR >> 8, DEST_ADDR & 0xFF, FREQ_OFFSET])


def parse_room_id(room_id: str):
    """'E803' → ('E', 803)."""
    s = room_id.strip().upper()
    if not s or s[0] not in "EASM" or not s[1:].isdigit():
        raise ValueError(f"강의실 ID 형식 오류: {room_id!r} (예: E803)")
    return s[0], int(s[1:])


def _hm(t: str):
    """'09:30' → (9, 30)."""
    h, m = t.split(":")
    return int(h), int(m)


def _finish(head: bytes) -> bytes:
    """head(=[CMD][len자리][...]) 에 len·crc8 채워 완성 프레임(라우팅 제외) 반환."""
    fr = bytearray(head)
    fr[1] = len(fr) + 1                  # +1 = 뒤에 붙을 crc 바이트
    fr.append(crc8(bytes(fr)))
    return bytes(fr)


def patch_inner_set(room_id: str, txn: int, day: str,
                    start: str, end: str, subject: str, professor: str,
                    type_: str = "수업", unit: int = 1) -> bytes:
    """라우팅 헤더 없는 패치 프레임(청크 재조립 대상). unit=대상 유닛(앞1/뒤2)."""
    bld, room = parse_room_id(room_id)
    sH, sM = _hm(start)
    eH, eM = _hm(end)
    ty = TYPE_MAP.get(type_, 1)
    sb = subject.encode("utf-8")
    pb = professor.encode("utf-8")
    body = (bytes([OP_SET, DAY_MAP[day], sH, sM, eH, eM, ty, len(sb)]) + sb
            + bytes([len(pb)]) + pb)
    head = bytes([CMD_SCHED_PATCH, 0, ord(bld), (room >> 8) & 0xFF, room & 0xFF,
                  unit & 0xFF, txn]) + body
    return _finish(head)


def patch_inner_del(room_id: str, txn: int, day: str, start: str, unit: int = 1) -> bytes:
    bld, room = parse_room_id(room_id)
    sH, sM = _hm(start)
    body = bytes([OP_DEL, DAY_MAP[day], sH, sM])
    head = bytes([CMD_SCHED_PATCH, 0, ord(bld), (room >> 8) & 0xFF, room & 0xFF,
                  unit & 0xFF, txn]) + body
    return _finish(head)


def patch_inner_clear(room_id: str, txn: int, day: str, unit: int = 1) -> bytes:
    bld, room = parse_room_id(room_id)
    body = bytes([OP_CLEAR_DAY, DAY_MAP[day]])
    head = bytes([CMD_SCHED_PATCH, 0, ord(bld), (room >> 8) & 0xFF, room & 0xFF,
                  unit & 0xFF, txn]) + body
    return _finish(head)


# 라우팅 헤더 포함 단일 전송용 (≤29B 프레임)
def build_patch_set(room_id, txn, day, start, end, subject, professor, type_="수업", unit=1):
    return routing_header() + patch_inner_set(room_id, txn, day, start, end, subject, professor, type_, unit)


def build_patch_del(room_id, txn, day, start, unit=1):
    return routing_header() + patch_inner_del(room_id, txn, day, start, unit)


def build_patch_clear(room_id, txn, day, unit=1):
    return routing_header() + patch_inner_clear(room_id, txn, day, unit)


# ─── 청크 분할 (inner 프레임 > 29B 일 때) ───────────────────
def chunk_inner(inner: bytes) -> list[bytes]:
    return [inner[i:i + CHUNK_PAYLOAD] for i in range(0, len(inner), CHUNK_PAYLOAD)]


def build_begin(room_id: str, txn: int, total_len: int, n_chunks: int,
                kind: int = 0, unit: int = 1) -> bytes:
    """청크 세션 시작: 라우팅 + [BEGIN][len][bld][rH][rL][unit][txn][kind][totalH][totalL][nChunks][crc].
    kind: 0=패치 프레임 / 1=reservations.json / 2=exam_periods.json. unit=대상 유닛(앞1/뒤2).
    totalLen 은 2바이트(uint16) — payload>255B(한글 예약 다건)에서 길이 wrap 방지."""
    bld, room = parse_room_id(room_id)
    head = bytes([CMD_SCHED_BEGIN, 0, ord(bld), (room >> 8) & 0xFF, room & 0xFF,
                  unit & 0xFF, txn, kind & 0xFF,
                  (total_len >> 8) & 0xFF, total_len & 0xFF, n_chunks & 0xFF])
    return routing_header() + _finish(head)


def build_data(txn: int, seq: int, payload: bytes) -> bytes:
    """청크 데이터: 라우팅 + [DATA][len][txn][seq][payload][crc]."""
    head = bytes([CMD_SCHED_DATA, 0, txn & 0xFF, seq & 0xFF]) + payload
    return routing_header() + _finish(head)


def build_layout(layout: int, day: str, hh: int, mm: int) -> bytes:
    """레이아웃 렌더 명령(브로드캐스트). 라우팅 헤더 포함."""
    return routing_header() + bytes([CMD_UPDATE, layout, DAY_MAP[day], hh, mm])


def build_time(epoch: int) -> bytes:
    """시간 브로드캐스트(라우팅 포함): [CMD_TIME][epoch_4B big-endian]. epoch=UTC."""
    e = int(epoch) & 0xFFFFFFFF
    return routing_header() + bytes([CMD_TIME,
                                     (e >> 24) & 0xFF, (e >> 16) & 0xFF,
                                     (e >> 8) & 0xFF, e & 0xFF])


def parse_ack(payload: bytes):
    """ESP→서버 ACK 페이로드(라우팅 헤더 없이 도착) 파싱.
    [CMD_ACK][bld][roomH][roomL][unit][txn][status][detail] (8B) → dict 또는 None."""
    if len(payload) < 8 or payload[0] != CMD_ACK:
        return None
    return {
        "building": chr(payload[1]),
        "room": (payload[2] << 8) | payload[3],
        "unit": payload[4],
        "txn": payload[5],
        "status": payload[6],
        "status_name": ACK_STATUS.get(payload[6], f"0x{payload[6]:02X}"),
        "detail": payload[7],
    }
