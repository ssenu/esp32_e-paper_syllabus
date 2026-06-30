# ESP 초기설정 모드 + BLE 강의실 설정 — 설계

작성일: 2026-06-10

## 1. 목적 / 배경

학기 시작 시 각 ESP(강의실 문에 붙는 e-Paper 시간표)를 한 대씩 돌아다니며
스마트폰으로 수동 설정하던 흐름을, **버튼 → 설정모드 → 폰 웹앱(BLE) → 설정** 흐름으로 만든다.

공장초기 펌웨어가 올라간 ESP는 아직 강의실 정보가 없다. 설정모드에서 **건물·호수(식별자)**
를 부여받아야 비로소 강의실 문에 장착할 수 있는 상태가 된다. (향후 schedule.json 업로드까지 확장)

## 2. 전체 아키텍처 (참고 — 이 스펙의 범위 밖 포함)

```
   ESP  ──(BLE)──►  핸드폰 브라우저(웹앱, 안드로이드 크롬)  ──(WiFi/인터넷)──►  서버(FastAPI)
        ◄─────────                                       ◄──────────────
   설정 채널            ↑ 브라우저가 BLE↔서버 다리 ↑              json 저장소·UI(Vue)
```

- **Web Bluetooth** 모델: 발견·연결은 서버가 아니라 **브라우저가 BLE 스캔/연결**로 수행.
  서버는 BLE를 모르는 "데이터 창고 + UI"이고, 브라우저가 BLE↔HTTP 변환기 역할.
- 대상 기기: **안드로이드 크롬**(Web Bluetooth 지원). iOS는 미지원 — 지원 대상 아님.
- 제약: Web Bluetooth는 HTTPS(보안 컨텍스트) 필요 — 서버 웹 스펙에서 다룸.

## 3. 이 스펙의 범위

### 포함 (첫 구현 단위)
ESP 펌웨어만으로 end-to-end 검증되는 단위:
- 버튼(P04)으로 **운영 ↔ 설정** 모드 토글
- e-paper "설정 모드" 화면 + **고유 식별자** 표시
- BLE 광고 + GATT로 **건물·호수(강의실 식별자) 설정 수신** → NVS 저장
- 검증: 안드로이드 **nRF Connect** 앱 (서버·Vue 불필요)

### 제외 (다음 스펙들)
- 서버 웹 (FastAPI + Vue.js) — 발견/연결/설정 UI
- BLE로 schedule.json 업로드 (GATT 구조는 확장 가능하게 설계만 해둠)
- HAT 무선설정(0xC0) 자가화 — 별도 작업 (M0/M1 배선·모드 확정은 완료됨, 3-5 노트 참조)

## 4. 하드웨어

| 용도 | ESP32 GPIO | 비고 |
|---|---|---|
| e-Paper (BUSY/RST/DC/CS/SCK/MOSI) | 25/26/27/15/13/14 | 기존 (보드 하드와이어) |
| LoRa UART (RX/TX) | 16 / 17 | 기존 |
| LoRa M0 / M1 | 32 / 33 | 기존 (모드 제어, 3-5 노트) |
| **설정 버튼** | **GPIO4** | 신규. `INPUT_PULLUP`, 버튼↔GND, 눌림=LOW |

버튼 배선: `GPIO4 ── 버튼 ── GND` (내부 풀업 사용, 외부 저항 불필요).
부팅 스트랩 핀 아님 → 부팅 시 눌려도 안전.

## 5. 모드 상태머신

```
enum Mode { OPERATION, SETTING }     // 부팅 기본 = OPERATION

버튼 P04: INPUT_PULLUP, 눌림=LOW, 50ms 디바운스, falling edge 감지
 └ 눌림 확정 시:
     if (millis() - lastSwitch < 10000)  → 무시            // 10초 락아웃
     else                                → toggle(mode); lastSwitch = millis();
```

- **OPERATION → SETTING**: BLE 광고 시작 → e-paper "설정 모드" 화면 그림 → LoRa 수신 무시
- **SETTING → OPERATION**: BLE 정지 → 운영 화면 복귀 → LoRa 수신 재개
- **10초 락아웃**: 두 방향 전환 직후 모두 적용. e-paper 갱신(~7초) 중 버튼 재입력으로 화면이
  꼬이는 것을 방지. 락 동안의 버튼 입력은 큐잉하지 않고 그냥 버린다.
- 부팅 시 전원 인가 = OPERATION (평소처럼 LoRa 수신/렌더).

## 6. 식별자 & 저장 (NVS)

작은 설정값이므로 SPIFFS(=schedule.json 전용) 대신 **NVS(Preferences)** 에 저장.

```
namespace "cfg":
  building   : char     // 'E' | 'A' | 'S' | 'M'
  room       : uint16   // 예: 803  (유효 1~9999)
  configured : bool     // 설정 완료 여부
```

### 건물 접두

| 건물 | 접두 |
|---|---|
| 공학관 (Engineering) | `E` |
| 예체능관 (Arts) | `A` |
| 사회교육관 (Social) | `S` |
| 본관 (Main) | `M` |

### 식별자 문자열 결정 (화면·BLE 이름에 공통)
- **설정 완료**(`configured=true`): `building + room` → 예 `"E803"`
- **미설정**(공장초기): `"NEW-" + MAC 하위 2바이트(hex 4자리)` → 예 `"NEW-3C7A"`
- 부팅 시 NVS 로드 → 식별자 1회 결정 후 화면·BLE 광고 이름에 사용.

## 7. e-paper 설정모드 화면

```
┌─────────────────────────┐
│                         │
│        설정 모드        │   ← 큰 글씨
│                         │
│         E803            │   ← 식별자 (미설정 시 NEW-3C7A)
│                         │
│   BLE 연결 대기 중...    │   ← 상태 한 줄
└─────────────────────────┘
```

- **운영 복귀 시**: 마지막으로 받은 LoRa 레이아웃을 재렌더. 한 번도 받은 적 없으면 "대기중" 화면.
- 설정모드 화면 렌더는 기존 폰트/렌더 파이프라인(GxEPD2) 재사용.

## 8. BLE GATT 프로토콜

### 라이브러리
**NimBLE-Arduino** 사용 (내장 Bluedroid 대비 플래시/RAM 절반 이하 — `min_spiffs` 파티션에 적합).
`platformio.ini` `lib_deps`에 `h2zero/NimBLE-Arduino` 추가.

### GATT 구조

```
Service "ePaper Config"   UUID e9a40001-3c5b-4e6a-9f2d-1a7b8c0d2e4f

 ├ Char "Info"     UUID e9a40002-3c5b-4e6a-9f2d-1a7b8c0d2e4f   [Read | Notify]
 │    현재 상태(목록·확인용). 페이로드(바이너리, 6B):
 │      [configured 1B][building 1B][room_H 1B][room_L 1B][fw_ver 1B][lastErr 1B]
 │      lastErr: 0=정상, 1=잘못된 building, 2=잘못된 room
 │    Command 처리 후(성공·실패 모두) Notify로 폰에 통지.
 │
 └ Char "Command"  UUID e9a40003-3c5b-4e6a-9f2d-1a7b8c0d2e4f   [Write]
      폰 → ESP 명령: [CMD][payload...]
      CMD 0x01 = SET_ROOM : [building 1B 'E'/'A'/'S'/'M'][room_H 1B][room_L 1B]
      (향후 CMD 0x02 = SCHEDULE_CHUNK 등으로 확장)
```

### BLE 광고
- 광고 이름: `ePaper-<식별자>` → 예 `ePaper-E803` / `ePaper-NEW-3C7A`
- 광고에 Service UUID 포함 → 폰 웹앱이 필터링해 설정모드 ESP만 목록화.

### 설정 동작 흐름
1. 설정모드 진입 → BLE 광고 시작.
2. 폰 연결 → `Info` Read로 현재 상태 표시.
3. 폰이 `Command`에 `01 45 03 2B`(`'E'`, 803) Write.
4. ESP: **검증**(building ∈ {E,A,S,M}, room 1~9999) →
   - 유효: NVS 저장 → 화면 `E803`으로 갱신 → `Info` Notify(configured=true, lastErr=0).
   - 무효: 저장·화면 변경 안 함 → `Info` Notify(기존 상태 유지, lastErr=1 또는 2).

## 9. 검증 (서버·Vue 없이)

안드로이드 **nRF Connect** 앱으로 end-to-end:
1. 스캔 → `ePaper-NEW-3C7A` 발견 (BLE 광고 동작 확인).
2. 연결 → `Info` Read → `configured=false`.
3. `Command`에 `01 45 03 2B` Write → **화면이 `E803`으로 변경** + `Info` Notify 수신.
4. 버튼으로 운영모드 복귀 → 다시 설정모드 진입 → 식별자 `E803` 유지 확인.
5. **전원 재부팅** → NVS에서 `E803` 로드 확인 (영속성).
6. 잘못된 값(예: building `Z`) Write → 저장 거부·에러 상태 확인.

## 10. 데이터 모델 요약

| 항목 | 타입 | 저장 | 용도 |
|---|---|---|---|
| building | char (E/A/S/M) | NVS | 식별자 접두, LoRa 타겟팅(향후) |
| room | uint16 (1~9999) | NVS | 식별자 호수, LoRa 타겟팅(향후) |
| configured | bool | NVS | 설정 완료 여부 → 식별자/장착 가능 판단 |
| 식별자 문자열 | 파생값 | (런타임) | 화면 표시 + BLE 광고 이름 |
| mode | enum | RAM | 운영/설정 (부팅 시 OPERATION) |
| lastSwitch | uint32 | RAM | 10초 락아웃 타이머 |

## 11. 향후 확장 (다음 스펙)

- **서버 웹 (FastAPI + Vue.js)**: 설정모드 ESP 목록(브라우저 BLE 스캔 결과) UI, 설정값 서버 저장,
  schedule.json 저장소.
- **schedule.json BLE 업로드**: `Command` `CMD 0x02` + 청크 전송(BLE MTU 단위) → SPIFFS 저장.
- **LoRa 개별 타겟팅**: 서버가 building+room으로 특정 ESP만 브로드캐스트 페이로드 필터링(휴강 등).
- **HAT 0xC0 자가설정**: 부팅 시 M0/M1로 설정모드 진입해 HAT 레지스터 자가 구성 (3-5 노트의 시퀀스).

## 12. 가정 / 결정사항

- 대상 폰은 안드로이드(크롬). iOS 미지원.
- 식별자는 강의실 번호(건물+호수)로 통일 — 타겟팅 키·화면 표시·BLE 이름 공용.
- BLE 페이로드는 바이너리(명령 바이트 + 고정 필드). JSON 미사용(작고 명확하게).
- 설정모드 동안 LoRa는 무시(동시 처리 안 함) — 단순성 우선.
- UUID는 위 고정값 사용(커스텀 128-bit).
