# ESP 초기설정 모드 + BLE 강의실 설정 — 구현 플랜

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** 버튼(P04)으로 운영↔설정 모드를 토글하고, 설정모드에서 BLE로 건물·호수를 받아 NVS에 저장해 e-paper 식별자를 표시하는 펌웨어를 만든다.

**Architecture:** 순수 로직(식별자 문자열·BLE 명령 파싱)은 Arduino 비의존 모듈(`lib/`)로 분리해 PlatformIO native 단위테스트(Unity)로 TDD한다. 하드웨어 의존부(버튼·NVS·e-paper·NimBLE)는 기존 운영 `main.cpp`에 통합하고 빌드+시리얼+nRF Connect로 검증한다.

**Tech Stack:** ESP32 (Arduino, PlatformIO), GxEPD2(3색 800×480), Preferences(NVS), NimBLE-Arduino, Unity(native test).

**설계 문서:** `docs/superpowers/specs/2026-06-10-esp-setup-mode-ble-design.md`

---

## 사전 정보 (구현자 필독)

- **작업 루트**: `C:\MyCode\esp32Paper` (이하 경로는 이 루트 기준 상대경로).
- **pio 실행**: PowerShell에서 `& "$env:USERPROFILE\.platformio\penv\Scripts\pio.exe"`. 아래 명령의 `pio`를 이걸로 치환.
- **현재 상태**: `src/`에는 측정용 `lora_mode_test.cpp` + `fonts/`만 있음. 운영 펌웨어는 `backupCode/main.cpp`에 백업돼 있음(fonts/ 헤더 의존). `backupCode/timeTable.cpp`는 main.cpp의 구버전이므로 **src로 가져오지 말 것**(setup/loop 중복 정의).
- **포트**: 업로드·모니터 = COM3(115200). LoRa HAT = COM4.
- **기존 main.cpp 핵심**:
  - 전역 디스플레이: `GxEPD2_3C<GxEPD2_750c_Z08, GxEPD2_750c_Z08::HEIGHT/2> display(...)` (800×480, 흑/적/백).
  - 한글 출력 헬퍼: `ngPrintLine(display, text, x, y, maxX, color)` (KoreanFont.h).
  - `processUpdate(layout, day, hh, mm)`가 레이아웃을 렌더.
  - `loop()`는 `Serial2.available()` 시 5바이트 CMD_UPDATE를 읽어 `processUpdate` 호출.

---

## File Structure

| 파일 | 책임 | 신규/수정 |
|---|---|---|
| `lib/identity/identity.h` `.cpp` | 식별자 문자열 생성 (순수, Arduino 비의존) | 신규 |
| `lib/command/command.h` `.cpp` | BLE Command 페이로드 파싱·검증 (순수) | 신규 |
| `test/test_identity/test_identity.cpp` | identity 단위테스트 | 신규 |
| `test/test_command/test_command.cpp` | command 단위테스트 | 신규 |
| `platformio.ini` | `[env:native]` + NimBLE 의존 추가 | 수정 |
| `src/main.cpp` | 운영 펌웨어 + 버튼/상태머신/NVS/설정화면/BLE 통합 | 복원 후 수정 |

`lib/`의 두 모듈은 `test_build_src = no`(PlatformIO 기본)이므로 native 테스트 시 `src/main.cpp`(Arduino 의존)를 컴파일하지 않고 라이브러리만 빌드한다. esp32 빌드에서는 `src`가 `#include "identity.h"`로 자동 참조한다.

---

## Task 1: identity 모듈 (식별자 문자열) — native TDD

식별자 규칙: 설정완료면 `"E803"`(building+room), 미설정이면 `"NEW-3C7A"`(MAC 하위 2바이트 hex).

**Files:**
- Create: `lib/identity/identity.h`, `lib/identity/identity.cpp`
- Create: `test/test_identity/test_identity.cpp`
- Modify: `platformio.ini` (native env 추가)

- [ ] **Step 1: native 테스트 환경 추가**

`platformio.ini` 끝에 아래 블록을 추가(기존 `[env:esp32dev]`는 그대로 둠):

```ini
[env:native]
platform = native
test_framework = unity
build_flags = -std=gnu++11
```

- [ ] **Step 2: 실패하는 테스트 작성**

Create `test/test_identity/test_identity.cpp`:

```cpp
#include <unity.h>
#include "identity.h"
#include <string.h>

void setUp() {}
void tearDown() {}

// 설정완료: "E803"
void test_configured_format() {
    char out[16];
    uint8_t mac[6] = {0x00,0x11,0x22,0x33,0x3C,0x7A};
    makeIdentifier('E', 803, true, mac, out, sizeof(out));
    TEST_ASSERT_EQUAL_STRING("E803", out);
}

// 미설정: "NEW-" + MAC 하위 2바이트 (대문자 hex)
void test_unconfigured_format() {
    char out[16];
    uint8_t mac[6] = {0xAA,0xBB,0xCC,0xDD,0x3C,0x7A};
    makeIdentifier('E', 0, false, mac, out, sizeof(out));
    TEST_ASSERT_EQUAL_STRING("NEW-3C7A", out);
}

// 다른 건물/호수
void test_configured_other() {
    char out[16];
    uint8_t mac[6] = {0,0,0,0,0,0};
    makeIdentifier('M', 101, true, mac, out, sizeof(out));
    TEST_ASSERT_EQUAL_STRING("M101", out);
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_configured_format);
    RUN_TEST(test_unconfigured_format);
    RUN_TEST(test_configured_other);
    return UNITY_END();
}
```

- [ ] **Step 3: 테스트 실패 확인**

Run: `pio test -e native`
Expected: 컴파일 실패 — `identity.h: No such file` 또는 `makeIdentifier` 미정의.

- [ ] **Step 4: 헤더 작성**

Create `lib/identity/identity.h`:

```cpp
#pragma once
#include <stdint.h>
#include <stddef.h>

// 식별자 문자열을 out에 기록.
//  configured=true  → "<building><room>"  예) "E803"
//  configured=false → "NEW-XXXX"           (mac[4],mac[5] 대문자 hex)
void makeIdentifier(char building, uint16_t room, bool configured,
                    const uint8_t mac[6], char* out, size_t outSize);
```

- [ ] **Step 5: 구현 작성**

Create `lib/identity/identity.cpp`:

```cpp
#include "identity.h"
#include <stdio.h>

void makeIdentifier(char building, uint16_t room, bool configured,
                    const uint8_t mac[6], char* out, size_t outSize) {
    if (configured) {
        snprintf(out, outSize, "%c%u", building, (unsigned)room);
    } else {
        snprintf(out, outSize, "NEW-%02X%02X", mac[4], mac[5]);
    }
}
```

- [ ] **Step 6: 테스트 통과 확인**

Run: `pio test -e native`
Expected: `test_identity` 3개 PASS.

- [ ] **Step 7: 커밋**

```bash
git add platformio.ini lib/identity test/test_identity
git commit -m "feat: identity 문자열 생성 모듈 + native 테스트"
```

---

## Task 2: command 모듈 (BLE 명령 파싱·검증) — native TDD

Command 페이로드 `[CMD][building][room_H][room_L]`. `CMD 0x01 = SET_ROOM`. 검증: building∈{E,A,S,M}, room 1~9999.

**Files:**
- Create: `lib/command/command.h`, `lib/command/command.cpp`
- Create: `test/test_command/test_command.cpp`

- [ ] **Step 1: 실패하는 테스트 작성**

Create `test/test_command/test_command.cpp`:

```cpp
#include <unity.h>
#include "command.h"

void setUp() {}
void tearDown() {}

// 정상: 'E', 803 (0x0323)
void test_valid() {
    uint8_t buf[4] = {0x01, 'E', 0x03, 0x23};
    SetRoom sr;
    TEST_ASSERT_EQUAL_INT(CMD_OK, parseSetRoom(buf, 4, &sr));
    TEST_ASSERT_EQUAL_CHAR('E', sr.building);
    TEST_ASSERT_EQUAL_UINT16(803, sr.room);
}

// 잘못된 building 'Z'
void test_bad_building() {
    uint8_t buf[4] = {0x01, 'Z', 0x03, 0x23};
    SetRoom sr;
    TEST_ASSERT_EQUAL_INT(CMD_ERR_BUILDING, parseSetRoom(buf, 4, &sr));
}

// room 0 (범위 밖)
void test_bad_room_zero() {
    uint8_t buf[4] = {0x01, 'E', 0x00, 0x00};
    SetRoom sr;
    TEST_ASSERT_EQUAL_INT(CMD_ERR_ROOM, parseSetRoom(buf, 4, &sr));
}

// 길이 부족
void test_bad_length() {
    uint8_t buf[2] = {0x01, 'E'};
    SetRoom sr;
    TEST_ASSERT_EQUAL_INT(CMD_ERR_FORMAT, parseSetRoom(buf, 2, &sr));
}

// 알 수 없는 CMD
void test_unknown_cmd() {
    uint8_t buf[4] = {0x09, 'E', 0x03, 0x23};
    SetRoom sr;
    TEST_ASSERT_EQUAL_INT(CMD_ERR_FORMAT, parseSetRoom(buf, 4, &sr));
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_valid);
    RUN_TEST(test_bad_building);
    RUN_TEST(test_bad_room_zero);
    RUN_TEST(test_bad_length);
    RUN_TEST(test_unknown_cmd);
    return UNITY_END();
}
```

- [ ] **Step 2: 테스트 실패 확인**

Run: `pio test -e native -f test_command`
Expected: 컴파일 실패 — `command.h` 없음.

- [ ] **Step 3: 헤더 작성**

Create `lib/command/command.h`:

```cpp
#pragma once
#include <stdint.h>

#define CMD_SET_ROOM 0x01

typedef enum {
    CMD_OK           = 0,
    CMD_ERR_BUILDING = 1,   // Info lastErr=1
    CMD_ERR_ROOM     = 2,   // Info lastErr=2
    CMD_ERR_FORMAT   = 3    // 길이/CMD 오류 → 응답 안 함
} CmdResult;

typedef struct {
    char     building;
    uint16_t room;
} SetRoom;

// buf=[CMD][building][room_H][room_L]. SET_ROOM만 처리.
CmdResult parseSetRoom(const uint8_t* buf, int len, SetRoom* out);
```

- [ ] **Step 4: 구현 작성**

Create `lib/command/command.cpp`:

```cpp
#include "command.h"

CmdResult parseSetRoom(const uint8_t* buf, int len, SetRoom* out) {
    if (len < 4 || buf[0] != CMD_SET_ROOM) return CMD_ERR_FORMAT;
    char b = (char)buf[1];
    if (b != 'E' && b != 'A' && b != 'S' && b != 'M') return CMD_ERR_BUILDING;
    uint16_t r = ((uint16_t)buf[2] << 8) | buf[3];
    if (r < 1 || r > 9999) return CMD_ERR_ROOM;
    out->building = b;
    out->room = r;
    return CMD_OK;
}
```

- [ ] **Step 5: 테스트 통과 확인**

Run: `pio test -e native`
Expected: `test_identity` + `test_command` 전부 PASS.

- [ ] **Step 6: 커밋**

```bash
git add lib/command test/test_command
git commit -m "feat: BLE 명령 파싱·검증 모듈 + native 테스트"
```

---

## Task 3: 운영 펌웨어 복원 + esp32 빌드 베이스라인

설정모드를 얹기 전에, 현재 src에 있는 측정용 cpp를 치우고 운영 펌웨어를 복원해 빌드가 통과하는 기준점을 만든다.

**Files:**
- Move: `src/lora_mode_test.cpp` → `backupCode/`
- Restore: `backupCode/main.cpp` → `src/main.cpp`

- [ ] **Step 1: 측정용 cpp 치우고 운영 펌웨어 복원**

```bash
# C:\MyCode\esp32Paper 에서 (PowerShell)
Move-Item src\lora_mode_test.cpp backupCode\ -Force
Copy-Item backupCode\main.cpp src\main.cpp -Force
```

`src/`에 `main.cpp` + `fonts/` 만 있는 상태가 되어야 함(다른 .cpp 없음).

- [ ] **Step 2: esp32 빌드 확인**

Run: `pio run -e esp32dev`
Expected: `[SUCCESS]`. (실패 시 `src/`에 setup/loop 가진 다른 .cpp가 남아있는지 확인)

- [ ] **Step 3: 커밋**

```bash
git add src/main.cpp src/lora_mode_test.cpp backupCode/lora_mode_test.cpp
git commit -m "chore: 운영 펌웨어 복원, 측정 cpp는 backupCode로"
```

---

## Task 4: 버튼 + 모드 상태머신 (시리얼 검증)

BLE·화면 없이 **버튼→모드토글→시리얼 로그**까지만. 디바운스 50ms, 전환 후 10초 락아웃.

**Files:**
- Modify: `src/main.cpp`

- [ ] **Step 1: 상수·전역·상태 추가 (파일 상단, 기존 #define 블록 근처)**

`src/main.cpp`의 `#define LORA_BAUD 9600` 줄 아래에 추가:

```cpp
// ─── 설정모드 ───────────────────────────────────────────────
#define BTN_PIN     4          // 설정 버튼 (INPUT_PULLUP, 눌림=LOW)
#define DEBOUNCE_MS 50
#define LOCKOUT_MS  10000       // 모드 전환 후 재입력 잠금 (e-paper 갱신 보호)

enum Mode { OPERATION, SETTING };
static Mode          g_mode       = OPERATION;
static unsigned long g_lastSwitch = 0;
```

- [ ] **Step 2: 버튼 처리 함수 추가 (setup() 정의 위)**

```cpp
// 버튼을 폴링하며 falling edge(눌림)에서 모드를 토글. 10초 락아웃 적용.
static void onModeChange();   // 전방 선언 (Task 5/7에서 정의)

static void handleButton() {
    static int           stable      = HIGH;   // 디바운스된 안정 상태
    static int           lastReading = HIGH;
    static unsigned long lastChange  = 0;

    int reading = digitalRead(BTN_PIN);
    if (reading != lastReading) {
        lastChange  = millis();
        lastReading = reading;
    }
    if (millis() - lastChange > DEBOUNCE_MS && reading != stable) {
        stable = reading;
        if (stable == LOW) {                       // 눌림 확정
            if (millis() - g_lastSwitch >= LOCKOUT_MS) {
                g_mode       = (g_mode == OPERATION) ? SETTING : OPERATION;
                g_lastSwitch = millis();
                Serial.printf("[MODE] -> %s\n", g_mode == SETTING ? "SETTING" : "OPERATION");
                onModeChange();
            } else {
                Serial.println("[MODE] 락아웃 중 — 무시");
            }
        }
    }
}
```

- [ ] **Step 3: 임시 onModeChange 정의 추가 (loop() 아래)**

Task 5/7에서 채울 자리. 지금은 로그만:

```cpp
static void onModeChange() {
    // Task 5: SETTING 진입 시 화면, Task 7: 복귀 처리. 지금은 비움.
}
```

- [ ] **Step 4: setup()에 버튼 핀 초기화 추가**

`setup()` 안 `Serial.begin(115200);` 다음 줄에 추가:

```cpp
    pinMode(BTN_PIN, INPUT_PULLUP);
```

- [ ] **Step 5: loop() 맨 앞에 버튼 처리 + 설정모드 가드 추가**

`loop()` 본문 맨 처음에 추가(기존 `if (Serial2.available() > 0)` 위):

```cpp
    handleButton();
    if (g_mode == SETTING) return;    // 설정모드에선 LoRa 무시
```

- [ ] **Step 6: 빌드·업로드**

Run: `pio run -e esp32dev -t upload`
Expected: `[SUCCESS]` 후 업로드 완료.

- [ ] **Step 7: 시리얼로 토글 검증**

Run: `pio device monitor -p COM3 -b 115200`
버튼을 누르며 확인:
- 누를 때마다 `[MODE] -> SETTING` / `[MODE] -> OPERATION` 번갈아 출력.
- 누른 직후 10초 내 다시 누르면 `[MODE] 락아웃 중 — 무시`.
(모니터 종료: `Ctrl+C`)

- [ ] **Step 8: 커밋**

```bash
git add src/main.cpp
git commit -m "feat: 설정 버튼 + 운영/설정 모드 상태머신 (10초 락아웃)"
```

---

## Task 5: NVS 설정 저장 + 부팅 시 식별자 결정 + 설정모드 화면

NVS에서 building/room/configured를 읽어 식별자 문자열을 만들고, 설정모드 진입 시 e-paper에 "설정 모드 / 식별자"를 그린다.

**Files:**
- Modify: `src/main.cpp`

- [ ] **Step 1: 헤더·전역 추가 (상단 include 블록에)**

`#include "fonts/TimeGlyphs.h"` 아래에 추가:

```cpp
#include <Preferences.h>
#include <esp_mac.h>     // esp_read_mac (코어 2.x에서 안 잡히면 <esp_system.h>로 교체)
#include "identity.h"
```

`g_lastSwitch` 선언 아래에 추가:

```cpp
static Preferences  g_prefs;
static char         g_cfgBuilding   = 'E';
static uint16_t     g_cfgRoom       = 0;
static bool         g_configured    = false;
static char         g_identifier[16] = "NEW-0000";
```

- [ ] **Step 2: NVS 로드/저장 + 식별자 재계산 함수 추가 (handleButton 위)**

```cpp
// NVS에서 설정 로드 후 식별자 문자열 재계산
static void recomputeIdentifier() {
    uint8_t mac[6];
    esp_read_mac(mac, ESP_MAC_WIFI_STA);
    makeIdentifier(g_cfgBuilding, g_cfgRoom, g_configured, mac,
                   g_identifier, sizeof(g_identifier));
}

static void loadConfig() {
    g_prefs.begin("cfg", true);                 // 읽기 전용
    g_configured  = g_prefs.getBool("cfgd", false);
    g_cfgBuilding = (char)g_prefs.getUChar("bld", 'E');
    g_cfgRoom     = g_prefs.getUShort("room", 0);
    g_prefs.end();
    recomputeIdentifier();
}

static void saveConfig(char building, uint16_t room) {
    g_prefs.begin("cfg", false);                // 쓰기
    g_prefs.putBool("cfgd", true);
    g_prefs.putUChar("bld", (uint8_t)building);
    g_prefs.putUShort("room", room);
    g_prefs.end();
    g_cfgBuilding = building;
    g_cfgRoom     = room;
    g_configured  = true;
    recomputeIdentifier();
}
```

- [ ] **Step 3: 설정모드 화면 함수 추가 (loadConfig 아래)**

`display`, `ngPrintLine`은 기존 전역. 식별자(ASCII)는 GFX 기본 폰트로 크게 출력:

```cpp
// "설정 모드" + 식별자 + 상태줄
static void drawSetupScreen(const char* statusLine) {
    display.setFullWindow();
    display.firstPage();
    do {
        display.fillScreen(GxEPD_WHITE);
        // "설정 모드" (한글, 기존 헬퍼)
        ngPrintLine(display, "설정 모드", 250, 120, 800, GxEPD_RED);
        // 식별자 (ASCII, 큰 글씨)
        display.setTextColor(GxEPD_BLACK);
        display.setTextSize(6);
        display.setCursor(300, 220);
        display.print(g_identifier);
        // 상태줄
        display.setTextSize(2);
        display.setCursor(260, 340);
        display.print(statusLine);
    } while (display.nextPage());
}
```

- [ ] **Step 4: setup()에서 loadConfig 호출**

`setup()`의 `if (!SPIFFS.begin(true))` 블록 다음 줄에 추가:

```cpp
    loadConfig();
    Serial.printf("[CFG] identifier=%s configured=%d\n", g_identifier, g_configured);
```

- [ ] **Step 5: onModeChange에서 설정화면 호출**

Task 4에서 비워둔 `onModeChange()`를 교체:

```cpp
static void onModeChange() {
    if (g_mode == SETTING) {
        drawSetupScreen("BLE 연결 대기 중...");
    }
    // OPERATION 복귀 렌더는 Task 7에서.
}
```

- [ ] **Step 6: 빌드·업로드·검증**

Run: `pio run -e esp32dev -t upload`
그 뒤 버튼으로 설정모드 진입 → e-paper에 **"설정 모드"** + 식별자 `NEW-XXXX`(미설정 상태) + "BLE 연결 대기 중..." 표시 확인. 시리얼에 `[CFG] identifier=NEW-XXXX configured=0`.

- [ ] **Step 7: 커밋**

```bash
git add src/main.cpp
git commit -m "feat: NVS 설정 저장 + 식별자 결정 + 설정모드 화면"
```

---

## Task 6: NimBLE GATT — 강의실 설정 수신

설정모드에서 BLE 광고를 켜고, Command Write를 받아 파싱·검증→저장→화면 갱신→Info Notify 한다.

**Files:**
- Modify: `platformio.ini` (NimBLE 의존)
- Modify: `src/main.cpp`

- [ ] **Step 1: NimBLE 의존 추가**

`platformio.ini`의 `[env:esp32dev]` `lib_deps`에 한 줄 추가:

```ini
    h2zero/NimBLE-Arduino@^1.4.3
```

- [ ] **Step 2: BLE 헤더·UUID·전역 추가 (main.cpp 상단)**

`#include "identity.h"` 아래:

```cpp
#include <NimBLEDevice.h>
#include "command.h"

#define FW_VER       1
#define SVC_UUID     "e9a40001-3c5b-4e6a-9f2d-1a7b8c0d2e4f"
#define INFO_UUID    "e9a40002-3c5b-4e6a-9f2d-1a7b8c0d2e4f"
#define CMD_UUID     "e9a40003-3c5b-4e6a-9f2d-1a7b8c0d2e4f"

static NimBLEServer*         g_bleServer = nullptr;
static NimBLECharacteristic* g_infoChar  = nullptr;
static bool                  g_bleInited = false;
```

- [ ] **Step 3: Info 페이로드 갱신 함수 추가 (saveConfig 아래)**

```cpp
// Info 특성 6B: [configured][building][room_H][room_L][fw_ver][lastErr]
static void updateInfo(uint8_t lastErr) {
    uint8_t b[6];
    b[0] = g_configured ? 1 : 0;
    b[1] = g_configured ? (uint8_t)g_cfgBuilding : 0;
    b[2] = (uint8_t)(g_cfgRoom >> 8);
    b[3] = (uint8_t)(g_cfgRoom & 0xFF);
    b[4] = FW_VER;
    b[5] = lastErr;
    if (g_infoChar) {
        g_infoChar->setValue(b, 6);
        g_infoChar->notify();
    }
}
```

- [ ] **Step 4: Command 콜백 추가 (updateInfo 아래)**

```cpp
class CmdCallbacks : public NimBLECharacteristicCallbacks {
    void onWrite(NimBLECharacteristic* c) override {
        std::string v = c->getValue();
        SetRoom sr;
        CmdResult r = parseSetRoom((const uint8_t*)v.data(), (int)v.size(), &sr);
        if (r == CMD_OK) {
            saveConfig(sr.building, sr.room);
            Serial.printf("[BLE] SET_ROOM ok -> %s\n", g_identifier);
            drawSetupScreen("설정 완료");
            updateInfo(0);
        } else if (r == CMD_ERR_BUILDING) {
            Serial.println("[BLE] 잘못된 building");
            updateInfo(1);
        } else if (r == CMD_ERR_ROOM) {
            Serial.println("[BLE] 잘못된 room");
            updateInfo(2);
        }
        // CMD_ERR_FORMAT 은 응답 안 함
    }
};
```

- [ ] **Step 5: BLE 시작/정지 함수 추가 (CmdCallbacks 아래)**

```cpp
static void startBle() {
    char advName[24];
    snprintf(advName, sizeof(advName), "ePaper-%s", g_identifier);

    if (!g_bleInited) {
        NimBLEDevice::init(advName);
        g_bleServer = NimBLEDevice::createServer();
        NimBLEService* svc = g_bleServer->createService(SVC_UUID);

        g_infoChar = svc->createCharacteristic(
            INFO_UUID, NIMBLE_PROPERTY::READ | NIMBLE_PROPERTY::NOTIFY);
        NimBLECharacteristic* cmdChar = svc->createCharacteristic(
            CMD_UUID, NIMBLE_PROPERTY::WRITE);
        cmdChar->setCallbacks(new CmdCallbacks());

        svc->start();
        g_bleInited = true;
    } else {
        NimBLEDevice::setDeviceName(advName);
    }

    updateInfo(0);

    NimBLEAdvertising* adv = NimBLEDevice::getAdvertising();
    adv->addServiceUUID(SVC_UUID);
    adv->setName(advName);
    adv->start();
    Serial.printf("[BLE] 광고 시작: %s\n", advName);
}

static void stopBle() {
    NimBLEDevice::getAdvertising()->stop();
    Serial.println("[BLE] 광고 정지");
}
```

- [ ] **Step 6: onModeChange에서 BLE 켜고/끄기**

`onModeChange()`를 교체:

```cpp
static void onModeChange() {
    if (g_mode == SETTING) {
        startBle();
        drawSetupScreen("BLE 연결 대기 중...");
    } else {
        stopBle();
        // OPERATION 복귀 렌더는 Task 7.
    }
}
```

- [ ] **Step 7: 빌드·업로드**

Run: `pio run -e esp32dev -t upload`
Expected: `[SUCCESS]`. (NimBLE 첫 빌드는 시간이 걸림. 플래시 용량 초과 시 `min_spiffs` 파티션 확인 — 이미 적용돼 있어야 함)

- [ ] **Step 8: nRF Connect로 검증 (안드로이드)**

1. 버튼으로 설정모드 진입 → 화면 `NEW-XXXX`, 시리얼 `[BLE] 광고 시작: ePaper-NEW-XXXX`.
2. nRF Connect 스캔 → `ePaper-NEW-XXXX` 발견 → CONNECT.
3. `Info`(...0002) Read → 6바이트 `00 00 00 00 01 00`(미설정).
4. `Command`(...0003)에 `01 45 03 2B` Write (`'E'`=0x45, 803=0x0323).
5. e-paper가 **`E803` / "설정 완료"** 로 갱신, 시리얼 `[BLE] SET_ROOM ok -> E803`, Info Notify `01 45 03 23 01 00`.
6. 잘못된 값 `01 5A 03 2B`(building 'Z') Write → 화면 안 바뀜, Notify lastErr=`01`.

- [ ] **Step 9: 영속성 검증**

전원 재부팅(USB 재연결) → 시리얼 `[CFG] identifier=E803 configured=1`. 설정모드 진입 시 화면 `E803`.

- [ ] **Step 10: 커밋**

```bash
git add platformio.ini src/main.cpp
git commit -m "feat: NimBLE GATT로 강의실 설정 수신·저장·통지"
```

---

## Task 7: 운영 복귀 렌더 + 최종 통합 검증

설정모드에서 나오면 마지막으로 받은 LoRa 레이아웃을 다시 그린다(받은 적 없으면 대기화면).

**Files:**
- Modify: `src/main.cpp`

- [ ] **Step 1: 마지막 레이아웃 저장 전역 추가**

`g_identifier` 선언 아래:

```cpp
static bool    g_hasLayout  = false;
static uint8_t g_lastLayout, g_lastDay, g_lastHH, g_lastMM;
```

- [ ] **Step 2: loop()에서 수신 시 마지막 값 저장**

`loop()` 안 `if (cmd == CMD_UPDATE)` 블록을 아래로 교체:

```cpp
        if (cmd == CMD_UPDATE) {
            g_hasLayout  = true;
            g_lastLayout = layout; g_lastDay = day;
            g_lastHH     = hh;     g_lastMM  = mm;
            processUpdate(layout, day, hh, mm);
        }
```

- [ ] **Step 3: 운영 복귀 화면 함수 추가 (drawSetupScreen 아래)**

```cpp
static void drawWaitingScreen() {
    display.setFullWindow();
    display.firstPage();
    do {
        display.fillScreen(GxEPD_WHITE);
        display.setTextColor(GxEPD_BLACK);
        display.setTextSize(3);
        display.setCursor(250, 200);
        display.print("대기중");
        display.setTextSize(2);
        display.setCursor(300, 260);
        display.print(g_identifier);
    } while (display.nextPage());
}

static void restoreOperationScreen() {
    if (g_hasLayout)
        processUpdate(g_lastLayout, g_lastDay, g_lastHH, g_lastMM);
    else
        drawWaitingScreen();
}
```

- [ ] **Step 4: onModeChange의 OPERATION 분기에서 복귀 렌더 호출**

`onModeChange()`의 `else` 블록을 교체:

```cpp
    } else {
        stopBle();
        restoreOperationScreen();
    }
```

- [ ] **Step 5: 빌드·업로드**

Run: `pio run -e esp32dev -t upload`
Expected: `[SUCCESS]`.

- [ ] **Step 6: 전체 시나리오 검증**

1. 부팅 → (LoRa 미수신 상태) 운영모드 → 설정모드 진입 → `E803` 화면.
2. 운영모드 복귀 → **"대기중" + E803** 화면(아직 레이아웃 없음).
3. COM4로 LoRa CMD_UPDATE 전송(`uv run --with pyserial server/testCode/6_test_scheduler.py` 등) → 레이아웃 렌더.
4. 설정모드 진입(레이아웃 가려짐) → 다시 운영모드 → **3에서 받은 레이아웃 재렌더**.
5. 10초 락아웃: 모드 전환 직후 버튼 → `[MODE] 락아웃 중 — 무시`.

- [ ] **Step 7: native 회귀 테스트**

Run: `pio test -e native`
Expected: identity/command 전부 PASS (모듈 변경 없음 확인).

- [ ] **Step 8: 커밋**

```bash
git add src/main.cpp
git commit -m "feat: 운영모드 복귀 시 마지막 레이아웃/대기화면 렌더"
```

---

## 완료 기준 (Definition of Done)

- `pio test -e native` 전부 PASS (identity 3 + command 5).
- `pio run -e esp32dev` 빌드 성공.
- 버튼 토글 + 10초 락아웃 동작 (시리얼 확인).
- 설정모드: e-paper "설정 모드"+식별자, BLE 광고 `ePaper-<id>`.
- nRF Connect로 `01 45 03 2B` Write → 화면 `E803` + Info Notify + NVS 영속.
- 잘못된 값 거부(lastErr 통지).
- 운영 복귀 시 마지막 레이아웃/대기화면 렌더, LoRa 수신 정상.

## 비고

- **NimBLE 버전**: `^1.4.3`(1.x) 기준. 콜백 시그니처가 다른 2.x를 쓰면 `onWrite(NimBLECharacteristic*, NimBLEConnInfo&)`로 바꿔야 함.
- **워크트리/빌드**: 편집은 워크트리, 빌드 대상이 `C:\MyCode\esp32Paper`로 분리돼 있으면 변경분을 복사 후 빌드. 한 곳에서 작업하면 무시.
- **schedule.json BLE 업로드·서버 웹**은 이 플랜 범위 밖(다음 스펙).
