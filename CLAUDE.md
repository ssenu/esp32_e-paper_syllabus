# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

> 모든 대화는 한국어로 진행한다.

## 프로젝트 개요

강의실 문 앞에 부착하는 **시간표 e-Paper 디스플레이**. ESP32가 **자체 시계 + 자기 schedule.json으로
상태를 스스로 판단**해 Waveshare 7.5" 3색(흑/백/적) e-Paper(800×480)에 강의실 상태
(수업중/쉬는시간/휴강/빈강의실/시험중)와 현재·이전·다음 수업을 렌더링한다(자율 렌더링).
서버(PC)는 (1) **매시 LoRa 시간 브로드캐스트**로 ESP 시계 동기, (2) **시간표 변경·예약·시험기간을
LoRa로 타겟 전송**, (3) 마스터 JSON 보관 + 초기설정만 담당한다.

- **펌웨어**: `src/main.cpp` — PlatformIO + Arduino framework (ESP32)
- **서버**: `server/web/` — FastAPI + Vue3 관리 웹앱(메인: 시간표·예약·시험기간 / 초기설정: BLE).
  `server/testCode/` — LoRa/BLE CLI 테스트 스크립트, `server/tools/` — 폰트/이미지 생성.

## 빌드 / 업로드 (PlatformIO)

```powershell
pio run                          # 펌웨어 빌드
pio run -t upload                # COM3로 업로드 (platformio.ini의 upload_port)
pio run -t uploadfs              # data/ → SPIFFS 업로드 (schedule.json 포함)
pio device monitor               # 시리얼 모니터 (115200 baud)
```

- **타깃 보드**: `esp32dev`, 파티션 `min_spiffs.csv` (큰 폰트 비트맵 때문에 코드 영역 확보 필요)
- **업로드 포트**: COM3 (ESP32 본체), 서버 LoRa HAT은 별도로 COM4 사용

## 서버 스크립트 실행

`server/testCode/`의 스크립트는 LoRa HAT(COM4, 9600 baud)으로 송신한다. `uv`로 실행:

```powershell
uv run --with pyserial server/testCode/6_test_scheduler.py   # 레이아웃 수동 송신
uv run server/testCode/5_rendering.py <pdf_path> [page]      # PDF → LoRa 전송
```

`server/.venv`에 Flask/PyMuPDF/Pillow 등이 설치되어 있다.

## 아키텍처

### LoRa 패킷 프로토콜

LoRa HAT 라우팅 헤더 `[ADDH][ADDL][CH]` = `[0xFF][0xFF][18]`는 **송신 HAT이 소비**(공중 전송 안 됨).
ESP 수신 = 페이로드만. 첫 바이트(CMD)로 구분. **링크 단일 전송 한계 ≈ 29B** → 큰 프레임은 청크 분할.
모든 상수의 단일 진실원은 `server/web/protocol.py` ↔ `src/main.cpp`(1:1 일치 필수).

- `CMD_UPDATE = 0x01` `[layout][day][hh][mm]` — 수동 레이아웃(테스트용, 자율 모드에선 미사용)
- `CMD_SCHED_PATCH = 0x02` `[len][bld][rH][rL][unit][txn][op][day]…[crc8]` — 슬롯 수정(타겟+유닛+CRC8)
- `CMD_SCHED_BEGIN = 0x03` `[len][bld][rH][rL][unit][txn][kind][totalH][totalL][nChunks][crc8]` — 청크 시작
  (kind: 0=패치프레임 / 1=reservations.json / 2=exam_periods.json; totalLen은 2바이트=payload>255B 대응)
- `CMD_SCHED_DATA  = 0x04` `[len][txn][seq][payload≤22][crc8]` — 청크 데이터(stop-and-wait, unit 무관)
- `CMD_TIME = 0x05` `[epoch_4B]` — 시간 브로드캐스트(매시, ESP가 TZ KST-9로 변환)
- `CMD_ACK = 0x10` `[bld][rH][rL][unit][txn][status][detail]` — **ESP→서버** 회신(유닛 포함)

**유닛(unit)**: 같은 호수 2대(앞문=1/뒷문=2) ACK 충돌 방지. ESP는 building+room+**unit**으로 필터,
서버는 호수의 `units` 목록만큼 **유닛별로 따로 전송**(각자 ACK). 단일 호수는 unit=1(기존과 동일).

`loop()`은 CMD별 **길이 프레이밍 누적 읽기**(`delay` 아님) + `g_clockSet` 시 20초 **자율 tick**.
HAT은 부팅 시 `configureLoraHat()`로 **전체 설정 자동 적용**(server/tools/config_hat.py와 동일:
주소0/채널868/공중2400/UART9600/버퍼240/고정전송, 레지스터 `00 00 00 62 E0 12 43 00 00`).
멱등(이미 일치면 생략). 전제: ESP↔HAT UART 9600(EBYTE 공장기본). `drainSerial2()`로 깨진 프레임 후 정리.

### 렌더링 파이프라인 (`src/main.cpp`) — 자율 렌더링

1. **시계**: `setClock(epoch)`(BLE SET_TIME 또는 LoRa CMD_TIME) → `g_clockSet`. 미동기면 렌더 보류
   (e-Paper가 마지막 이미지 유지). `nowFields()`로 요일/시·분.
2. `determineLayout(day,hh,mm)`: **우선순위 예약 > 시험기간 > 기본**.
   - 예약(`reservationDoc`, 오늘 날짜 & 시간) → 유형(`typeToLayout`: 시험5/휴강3/빈강의실4/특강6/수업1)
   - 시험기간(`examDoc`, 기간 내 & 슬롯 안) → 시험중(5)
   - 기본: 슬롯 안+mm<50 → 수업중(1), 슬롯 안+mm≥50 → **쉬는시간(2)**, 슬롯 밖 → 빈강의실(4)
3. `autonomousRender()`(20초 tick): 상태(layout+요일+현재슬롯)가 **바뀔 때만** 렌더(e-Paper 보호).
4. `processUpdate(layout,…)`: layout=0이면 determineLayout 자체 산출, 그 외는 override.
   `renderLayout(...)`로 그린다. **layout 매핑**:

   | layout | 상태 | 색상 |
   |--------|------|------|
   | 1 | 수업중 | RED |
   | 2 | 쉬는시간 | BLACK |
   | 3 | 휴강 | BLACK |
   | 4 | 빈강의실 | BLACK |
   | 5 | 시험중 | RED |
   | 6 | 특강 | RED |

3. 화면 좌측 상단에 대형 상태 이미지, 좌측 하단 테이블(과목명/담당교수/강의시간),
   우측에 이전·다음 수업 패널을 배치. 좌표는 `main.cpp` 상단 `#define`(X_DIV 등)으로 관리.

### 텍스트 렌더링 전략 — 이미지 vs 폰트 (중요)

e-Paper에서 픽셀 확대 시 계단 현상을 피하기 위해 **고정 텍스트는 미리 렌더한 비트맵 이미지**로,
**가변 텍스트(과목명·교수명)만 비트맵 폰트**로 그린다.

- **고정 텍스트 → PROGMEM 비트맵** (`src/fonts/`, `generate_images.py`로 생성):
  - `StatusImages.h` — 상태 레이블 대형 이미지 (수업중/쉬는시간/시험중/휴강/빈강의실/특강), 110px
  - `LabelImages.h` — UI 레이블 (과목명/담당교수/강의시간/이전 수업/다음 수업/없음), Bold 20px
  - `TimeGlyphs.h` — 시간 문자 `0~9 : -` 를 **비례폭** 글리프로. `getTimeGlyph(char)` /
    `timeStrWidth(const char*)` 제공. (고정폭 셀로 그리면 "1 3 : 0 0"처럼 벌어져 보이므로 비례폭 사용)
- **가변 텍스트 → 비트맵 폰트** (`KoreanFont.h` + `NanumGothic20.h`): 20×20px 고정폭 셀.
  `ngPrintLine()`로 그리고, `ngPrintBold()`는 1px 오프셋 4-pass로 굵게 처리.

`main.cpp`는 `drawBitmap(x, y, bmp, w, h, color)`(Adafruit_GFX)로 1-bit 비트맵을 블릿한다.

### 폰트/이미지 생성 스크립트 (`server/tools/`)

원본 폰트 `server/tools/NanumGothic.TTF`(2.3MB)를 Pillow로 래스터라이징해 헤더를 생성:

```powershell
python server/tools/generate_images.py   # StatusImages.h / LabelImages.h / TimeGlyphs.h 생성
python server/tools/convert_font.py       # NanumGothic20.h (전체 한글 음절 비트맵 폰트) 생성
```

기본 출력 경로는 `src/fonts/`. 상태 텍스트나 UI 레이블 문구를 바꾸려면 스크립트의 `labels` 리스트를
수정하고 재생성한 뒤 `pio run`으로 다시 빌드한다.

## 작업 시 주의사항

- **워크트리 격리**: 이 저장소(`C:\MyCode`)는 git worktree를 사용한다. 워크트리에서 편집한 뒤
  실제 빌드 대상(`C:\MyCode\esp32Paper\`)에도 반영해야 펌웨어에 적용된다.
- **워크트리의 NanumGothic.TTF가 손상(51KB)된 경우**가 있다 — 원본은 2.3MB. 이미지 생성 시
  `OSError: unknown file format`이 나면 원본 TTF를 워크트리로 복사한다.
- **layout 번호 일관성**: ESP32 `renderLayout()`의 switch와 서버 `6_test_scheduler.py`의
  `LAYOUT_NAMES`가 1:1로 일치해야 한다. 한쪽만 바꾸면 엉뚱한 상태가 표시된다.
- **시간표 데이터**: `data/schedule.json`이 SPIFFS의 원본. 형식은 `{room, schedule:{요일:[{start,end,subject,professor,type}]}}`.
  변경 후 `pio run -t uploadfs`로 반영한다.
