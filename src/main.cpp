// ============================================================
// 강의실 시간표 e-Paper 디스플레이
// LoRa [CMD][LAYOUT][요일][HH][MM] 수신
// → SPIFFS schedule.json 슬롯 검색 → 레이아웃 렌더링
// ============================================================

#include <Arduino.h>
#include <SPI.h>
#include <SPIFFS.h>
#include <GxEPD2_3C.h>
#include <ArduinoJson.h>
#include "fonts/KoreanFont.h"
#include "fonts/StatusImages.h"
#include "fonts/LabelImages.h"
#include "fonts/TimeGlyphs.h"
#include "fonts/AsciiGlyphs.h"
#include <Preferences.h>
#include <esp_mac.h>     // esp_read_mac (코어 2.x에서 안 잡히면 <esp_system.h>로 교체)
#include "identity.h"
#include <NimBLEDevice.h>
#include "command.h"
#include <time.h>
#include <sys/time.h>

#define FW_VER       1
#define SVC_UUID     "e9a40001-3c5b-4e6a-9f2d-1a7b8c0d2e4f"
#define INFO_UUID    "e9a40002-3c5b-4e6a-9f2d-1a7b8c0d2e4f"
#define CMD_UUID     "e9a40003-3c5b-4e6a-9f2d-1a7b8c0d2e4f"
#define SCHED_UUID   "e9a40004-3c5b-4e6a-9f2d-1a7b8c0d2e4f"

// BLE schedule.json 업로드 프레이밍
#define SCHED_BUF    2048      // 조립 버퍼 (현재 ~700B + 확장 여유)
#define SCH_OP_BEGIN 0x01      // [0x01][len_H][len_L]
#define SCH_OP_DATA  0x02      // [0x02][bytes...]

static NimBLEServer*         g_bleServer = nullptr;
static NimBLECharacteristic* g_infoChar  = nullptr;
static NimBLECharacteristic* g_schedChar = nullptr;
static bool                  g_bleInited = false;

static uint8_t  g_schedBuf[SCHED_BUF];
static uint16_t g_schedExpected = 0;   // BEGIN에서 선언된 전체 길이
static uint16_t g_schedRecv     = 0;   // 누적 수신 바이트

// BLE 콜백에서 e-Paper 렌더를 직접 돌리면 콜백이 ~15초 막혀 ATT/연결 타임아웃이 난다.
// 콜백은 플래그만 세우고, 실제 렌더는 loop()에서 처리한다.
static volatile bool g_pendingTestRender = false;

// LoRa 청크 재조립 세션 (g_schedBuf 공유)
static bool     g_chunkActive = false;
static uint8_t  g_chunkTxn    = 0;     // 활성 세션 txn
static uint8_t  g_chunkN      = 0;     // 기대 청크 수
static uint16_t g_chunkLen    = 0;     // 재조립 전체 길이
static uint32_t g_chunkMask   = 0;     // 수신 비트맵(최대 32청크)
static uint8_t  g_chunkKind   = 0;     // 0=패치프레임 1=reservations.json 2=exam_periods.json

// ─── 핀 ─────────────────────────────────────────────────────
#define EPD_BUSY 25
#define EPD_RST  26
#define EPD_DC   27
#define EPD_CS   15
#define EPD_SCK  13
#define EPD_MOSI 14

#define LORA_RX   16
#define LORA_TX   17
#define LORA_BAUD 9600
#define LORA_M0   32       // HAT 모드 제어 (전송모드 = M0 LOW, M1 LOW)
#define LORA_M1   33

// ─── 설정모드 ───────────────────────────────────────────────
#define BTN_PIN     4          // 설정 버튼 (INPUT_PULLUP, 눌림=LOW)
#define DEBOUNCE_MS 50
#define LOCKOUT_MS  10000       // 모드 전환 후 재입력 잠금 (e-paper 갱신 보호)

enum Mode { OPERATION, SETTING };
static Mode          g_mode       = OPERATION;
static unsigned long g_lastSwitch = 0;

static Preferences  g_prefs;
static char         g_cfgBuilding    = 'E';
static uint16_t     g_cfgRoom        = 0;
static uint8_t      g_cfgUnit        = 1;     // 앞문=1 / 뒷문=2 (LoRa 타겟 + ACK 구분)
static bool         g_configured     = false;
static char         g_identifier[18] = "NEW-0000";

static bool    g_hasLayout  = false;
static uint8_t g_lastLayout, g_lastDay, g_lastHH, g_lastMM;

// ─── 자율 렌더링 시계/상태 ──────────────────────────────────
static bool          g_clockSet   = false;   // 첫 시간동기 전 false → 렌더 보류
static unsigned long g_lastTick   = 0;        // 자율 tick 타이머
// 마지막 렌더 상태(변화 시에만 재렌더 — e-Paper 보호)
static int           g_renderLayout   = -1;
static int           g_renderDay      = -1;
static int           g_renderCurStart = -2;   // 현재 슬롯 시작(분), 슬롯 없으면 -1

// ─── LoRa 명령 ──────────────────────────────────────────────
// 레이아웃 렌더(기존, 브로드캐스트): [CMD_UPDATE][LAYOUT][요일][HH][MM] (5B, CRC 없음)
#define CMD_UPDATE 0x01
// 스케줄 수정(신규, 강의실 지정): [CMD][len][bld][roomH][roomL][txn]...[crc8]
//   len = 프레임 전체 바이트 수(CMD~CRC 포함), crc8 = fr[0..len-2] 위에 계산
#define CMD_SCHED_PATCH  0x02   // [..][op][day][op페이로드][crc8]  (단일 패킷)
#define CMD_SCHED_BEGIN  0x03   // 청크 시작: [len][bld][rH][rL][txn][totalLen][nChunks][crc]
#define CMD_SCHED_DATA   0x04   // 청크 데이터: [len][txn][seq][payload≤22][crc]
#define CMD_TIME         0x05   // 시간 브로드캐스트: [CMD_TIME][epoch_4B big-endian] (5B 고정)
#define CMD_ACK          0x10   // ESP→서버: [CMD_ACK][bld][roomH][roomL][txn][status][detail]

// BLE CMD 특성 명령 (command.h CMD_SET_ROOM=0x01 과 같은 네임스페이스)
#define CMD_SET_TIME     0x02   // [CMD_SET_TIME][epoch_4B big-endian]
#define CMD_TEST_RENDER  0x03   // [CMD_TEST_RENDER] — 현재 상태 강제 렌더(미리보기)

// 청크 페이로드 크기(서버와 1:1). DATA 프레임 = 5(헤더+crc) + 22 = 27B ≤ 29B 링크 한계
#define CHUNK_PAYLOAD   22

// 슬롯 패치 op
#define OP_SET        1   // [day][sH][sM][eH][eM][type][subjLen][subj…][profLen][prof…]
#define OP_DEL        2   // [day][sH][sM]
#define OP_CLEAR_DAY  3   // [day]

// ACK status
#define ACK_OK        0x00
#define ACK_BAD_CRC   0x01
#define ACK_BAD_JSON  0x02
#define ACK_MISSING   0x03   // 누락 청크 있음, detail=다음 누락 seq
#define ACK_BEGIN     0x04   // 청크 세션 시작 확인, detail=nChunks
#define ACK_DATA      0x05   // 청크 수신 확인, detail=seq

// 슬롯 type enum ↔ 문자열
#define SLOT_TYPE_CLASS 1   // "수업"
#define SLOT_TYPE_EXAM  2   // "시험"

// ─── 레이아웃 좌표 상수 (800×480) ───────────────────────────
#define X_DIV        470
#define Y_STATUS_END 256
#define X_LABEL_END  150
#define Y_ROW2       330
#define Y_ROW3       404
#define Y_RIGHT_MID  240
#define PAD            8

// ─── 디스플레이 ─────────────────────────────────────────────
GxEPD2_3C<GxEPD2_750c_Z08, GxEPD2_750c_Z08::HEIGHT / 2> display(
    GxEPD2_750c_Z08(EPD_CS, EPD_DC, EPD_RST, EPD_BUSY)
);

static JsonDocument scheduleDoc;
static bool         scheduleLoaded = false;

// 예약(일회성)·시험기간 — 각자 이 강의실 것만 보관(SPIFFS)
static JsonDocument reservationDoc;   // [{date,start,end,type,subject,professor}]
static JsonDocument examDoc;          // [{date_start,date_end}]

// ════════════════════════════════════════════════════════════
// 유틸리티
// ════════════════════════════════════════════════════════════

static int utf8CharCount(const char* s) {
    int n = 0;
    const uint8_t* p = (const uint8_t*)s;
    while (*p) {
        if      (*p < 0x80)            p++;
        else if ((*p & 0xE0) == 0xC0)  p += 2;
        else if ((*p & 0xF0) == 0xE0)  p += 3;
        else                           p++;
        n++;
    }
    return n;
}

static const char* dayKey(uint8_t d) {
    switch (d) {
        case 1: return "월"; case 2: return "화"; case 3: return "수";
        case 4: return "목"; case 5: return "금"; case 6: return "토";
        case 7: return "일"; default: return "";
    }
}

static int toMin(const char* t) {
    if (!t || strlen(t) < 5) return -1;
    return atoi(t) * 60 + atoi(t + 3);
}

static void makeTimeStr(const char* s, const char* e, char* out, size_t sz) {
    snprintf(out, sz, "%s - %s", s, e);
}

// ════════════════════════════════════════════════════════════
// 폰트 헬퍼 (가변 텍스트용)
// ════════════════════════════════════════════════════════════

static void ngPrintBold(const char* text, int16_t x, int16_t y,
                         int16_t maxX, uint16_t color = GxEPD_BLACK) {
    ngPrintLine(display, text, x,     y,     maxX, color);
    ngPrintLine(display, text, x + 1, y,     maxX, color);
    ngPrintLine(display, text, x,     y + 1, maxX, color);
    ngPrintLine(display, text, x + 1, y + 1, maxX, color);
}

// ════════════════════════════════════════════════════════════
// 이미지 렌더 헬퍼
// ════════════════════════════════════════════════════════════

struct LabelImg { uint16_t w, h; const uint8_t* bmp; };

static const LabelImg LBL_GWAMOK    = {LI_GWAMOK_W,    LI_GWAMOK_H,    LI_GWAMOK_bmp};
static const LabelImg LBL_GYOSU     = {LI_GYOSU_W,     LI_GYOSU_H,     LI_GYOSU_bmp};
static const LabelImg LBL_GANGSIGAN = {LI_GANGSIGAN_W, LI_GANGSIGAN_H, LI_GANGSIGAN_bmp};
static const LabelImg LBL_IJEON     = {LI_IJEON_W,     LI_IJEON_H,     LI_IJEON_bmp};
static const LabelImg LBL_DAEUM     = {LI_DAEUM_W,     LI_DAEUM_H,     LI_DAEUM_bmp};
static const LabelImg LBL_EOPEUM    = {LI_EOPEUM_W,    LI_EOPEUM_H,    LI_EOPEUM_bmp};

static void blitLabel(const LabelImg& img, int16_t x, int16_t y) {
    display.drawBitmap(x, y, img.bmp, img.w, img.h, GxEPD_BLACK);
}

static void blitLabelCentered(const LabelImg& img, int16_t areaX, int16_t areaW, int16_t y) {
    int16_t x = areaX + (areaW - (int16_t)img.w) / 2;
    if (x < areaX + 2) x = areaX + 2;
    blitLabel(img, x, y);
}

// 시간 문자열 렌더 (비례폭 글리프)
static void drawTimeStr(const char* t, int16_t x, int16_t y, int16_t maxX) {
    int16_t cx = x;
    for (const char* p = t; *p; p++) {
        TimeGlyph g = getTimeGlyph(*p);
        if (!g.w) continue;
        if (cx + (int16_t)g.w > maxX) break;
        if (g.bmp) {
            int16_t gy = y + (TG_H - (int16_t)g.h) / 2;
            display.drawBitmap(cx, gy, g.bmp, g.w, g.h, GxEPD_BLACK);
        }
        cx += g.w + 1;
    }
}

static void drawTimeStrCentered(const char* t, int16_t areaX, int16_t areaW, int16_t y) {
    int16_t tw = timeStrWidth(t);
    int16_t x  = areaX + (areaW - tw) / 2;
    if (x < areaX + 4) x = areaX + 4;
    drawTimeStr(t, x, y, areaX + areaW - 4);
}

// ASCII 문자열 렌더 (비례폭 글리프) — BLE 광고명용
static void drawAsciiStr(const char* t, int16_t x, int16_t y,
                         int16_t maxX, uint16_t color = GxEPD_BLACK) {
    int16_t cx = x;
    for (const char* p = t; *p; p++) {
        AsciiGlyph g = getAsciiGlyph(*p);
        if (!g.w) continue;
        if (cx + (int16_t)g.w > maxX) break;
        if (g.bmp) {
            int16_t gy = y + (AG_H - (int16_t)g.h) / 2;
            display.drawBitmap(cx, gy, g.bmp, g.w, g.h, color);
        }
        cx += g.w + 1;
    }
}

// ════════════════════════════════════════════════════════════
// 공통 그리기
// ════════════════════════════════════════════════════════════

static void drawLayout() {
    display.drawRect(0, 0, 800, 480, GxEPD_BLACK);
    display.drawFastVLine(X_DIV, 0, 480, GxEPD_BLACK);
    display.drawFastHLine(0, Y_STATUS_END, X_DIV, GxEPD_BLACK);
    display.drawFastVLine(X_LABEL_END, Y_STATUS_END, 480 - Y_STATUS_END, GxEPD_BLACK);
    display.drawFastHLine(0, Y_ROW2, X_DIV, GxEPD_BLACK);
    display.drawFastHLine(0, Y_ROW3, X_DIV, GxEPD_BLACK);
    display.drawFastHLine(X_DIV, Y_RIGHT_MID, 800 - X_DIV, GxEPD_BLACK);
}

// 테이블 행: 레이블 이미지 + 한글 텍스트 값
static void drawTableRowText(const LabelImg& lbl, const char* value,
                              int16_t rowY, int16_t rowH) {
    int16_t ty = rowY + (rowH - (int16_t)lbl.h) / 2;
    blitLabelCentered(lbl, 0, X_LABEL_END, ty);

    if (value && *value) {
        int16_t tvy    = rowY + (rowH - NG20_H) / 2;
        int16_t vAreaW = X_DIV - X_LABEL_END;
        int16_t vx     = X_LABEL_END + (vAreaW - utf8CharCount(value) * NG20_W) / 2;
        if (vx < X_LABEL_END + 4) vx = X_LABEL_END + 4;
        ngPrintBold(value, vx, tvy, X_DIV - 2);
    }
}

// 테이블 행: 레이블 이미지 + 시간 문자열 값
static void drawTableRowTime(const LabelImg& lbl, const char* value,
                              int16_t rowY, int16_t rowH) {
    int16_t ty = rowY + (rowH - (int16_t)lbl.h) / 2;
    blitLabelCentered(lbl, 0, X_LABEL_END, ty);

    if (value && *value) {
        int16_t tvy    = rowY + (rowH - TG_H) / 2;
        int16_t vAreaW = X_DIV - X_LABEL_END;
        drawTimeStrCentered(value, X_LABEL_END, vAreaW, tvy);
    }
}

// 우측 패널 슬롯 1개 표시
static void drawSlotInfo(const LabelImg& hdr, JsonObjectConst slot,
                          int16_t secY, int16_t secMaxY) {
    int16_t x    = X_DIV + PAD;
    int16_t y    = secY + PAD;
    int16_t maxX = 800 - PAD;

    blitLabel(hdr, x, y);
    y += hdr.h + 8;

    if (!slot.isNull()) {
        char t[20];
        makeTimeStr(slot["start"] | "", slot["end"] | "", t, sizeof(t));
        drawTimeStr(t, x, y, maxX);                          y += TG_H   + 4;
        ngPrintBold(slot["subject"]   | "", x, y, maxX);     y += NG20_H + 4;
        ngPrintLine(display, slot["professor"] | "", x, y, maxX);
    } else {
        blitLabel(LBL_EOPEUM, x, y);
    }
}

// ════════════════════════════════════════════════════════════
// 공통 렌더링
// layout: 1=수업중(RED)  2=쉬는시간  3=휴강  4=빈강의실  5=시험중(RED)  6=특강(RED)
// ════════════════════════════════════════════════════════════

static void renderLayout(uint8_t layout,
                          JsonObjectConst cur,
                          JsonObjectConst prev,
                          JsonObjectConst next,
                          JsonObjectConst nextNext) {
    const uint8_t* si_bmp  = nullptr;
    uint16_t       si_w = 0, si_h = 0;
    uint16_t       labelColor = GxEPD_BLACK;

    switch (layout) {
        case 1: si_bmp = SI_SUEOP_bmp;   si_w = SI_SUEOP_W;   si_h = SI_SUEOP_H;   labelColor = GxEPD_RED;   break;
        case 2: si_bmp = SI_SWISI_bmp;   si_w = SI_SWISI_W;   si_h = SI_SWISI_H;   labelColor = GxEPD_BLACK; break;
        case 3: si_bmp = SI_HYUKANG_bmp; si_w = SI_HYUKANG_W; si_h = SI_HYUKANG_H; labelColor = GxEPD_BLACK; break;
        case 4: si_bmp = SI_BIN_bmp;     si_w = SI_BIN_W;     si_h = SI_BIN_H;     labelColor = GxEPD_BLACK; break;
        case 5: si_bmp = SI_SIHEOM_bmp;  si_w = SI_SIHEOM_W;  si_h = SI_SIHEOM_H;  labelColor = GxEPD_RED;   break;
        case 6: si_bmp = SI_TEUKGANG_bmp; si_w = SI_TEUKGANG_W; si_h = SI_TEUKGANG_H; labelColor = GxEPD_RED; break;
        default: return;
    }

    char timeStr[20] = "";
    if (!cur.isNull())
        makeTimeStr(cur["start"] | "", cur["end"] | "", timeStr, sizeof(timeStr));

    display.setFullWindow();
    display.firstPage();
    do {
        display.fillScreen(GxEPD_WHITE);
        drawLayout();

        // 상태 레이블 (좌측 상단 영역 중앙)
        if (si_bmp) {
            int16_t sx = (X_DIV - (int16_t)si_w) / 2;
            int16_t sy = (Y_STATUS_END - (int16_t)si_h) / 2;
            display.drawBitmap(sx, sy, si_bmp, si_w, si_h, labelColor);
        }

        // 테이블 3행
        drawTableRowText(LBL_GWAMOK,    cur.isNull() ? "" : (cur["subject"]   | ""), Y_STATUS_END, Y_ROW2 - Y_STATUS_END);
        drawTableRowText(LBL_GYOSU,     cur.isNull() ? "" : (cur["professor"] | ""), Y_ROW2,       Y_ROW3 - Y_ROW2);
        drawTableRowTime(LBL_GANGSIGAN, timeStr,                                      Y_ROW3,       480    - Y_ROW3);

        // 우측 패널
        drawSlotInfo(LBL_IJEON, prev, 0, Y_RIGHT_MID);

        // 다음 수업
        {
            int16_t x = X_DIV + PAD, y = Y_RIGHT_MID + PAD, maxX = 800 - PAD;
            blitLabel(LBL_DAEUM, x, y);
            y += LBL_DAEUM.h + 8;

            if (next.isNull()) {
                blitLabel(LBL_EOPEUM, x, y);
            } else {
                char t[20];
                makeTimeStr(next["start"] | "", next["end"] | "", t, sizeof(t));
                drawTimeStr(t,                               x, y, maxX); y += TG_H   + 4;
                ngPrintBold(next["subject"]   | "",          x, y, maxX); y += NG20_H + 4;
                ngPrintLine(display, next["professor"] | "", x, y, maxX); y += NG20_H + 12;

                if (!nextNext.isNull()) {
                    makeTimeStr(nextNext["start"] | "", nextNext["end"] | "", t, sizeof(t));
                    drawTimeStr(t,                                   x, y, maxX); y += TG_H   + 4;
                    ngPrintBold(nextNext["subject"]   | "",          x, y, maxX); y += NG20_H + 4;
                    ngPrintLine(display, nextNext["professor"] | "", x, y, maxX);
                }
            }
        }
    } while (display.nextPage());
}

// ════════════════════════════════════════════════════════════
// 슬롯 검색 + 렌더링 분기
// ════════════════════════════════════════════════════════════

// 현재 슬롯 인덱스(start≤now<end), 없으면 -1
static int findCurSlot(JsonArrayConst slots, int now) {
    for (int i = 0; i < (int)slots.size(); i++) {
        int s = toMin(slots[i]["start"] | "");
        int e = toMin(slots[i]["end"]   | "");
        if (s >= 0 && e >= 0 && now >= s && now < e) return i;
    }
    return -1;
}

// 예약 유형 문자열 → 레이아웃 번호
static uint8_t typeToLayout(const char* t) {
    if (!strcmp(t, "시험"))    return 5;
    if (!strcmp(t, "휴강"))    return 3;
    if (!strcmp(t, "빈강의실")) return 4;
    if (!strcmp(t, "특강"))    return 6;
    if (!strcmp(t, "수업"))    return 1;
    return 1;                                  // 그 외 → 수업중
}

// 오늘 날짜 문자열("YYYY-MM-DD"). 시계 미설정이면 빈 문자열.
static void todayStr(char* out, size_t sz) {
    out[0] = 0;
    if (!g_clockSet) return;
    time_t t = time(nullptr); struct tm lt; localtime_r(&t, &lt);
    snprintf(out, sz, "%04d-%02d-%02d", lt.tm_year + 1900, lt.tm_mon + 1, lt.tm_mday);
}

// 지금(now=분) 활성인 예약 객체. 없으면 null. (오늘 날짜 & start≤now<end)
static JsonObjectConst activeReservation(int now) {
    char today[11]; todayStr(today, sizeof(today));
    if (!today[0]) return JsonObjectConst();
    for (JsonObjectConst r : reservationDoc.as<JsonArrayConst>()) {
        if (strcmp(r["date"] | "", today) != 0) continue;
        int s = toMin(r["start"] | ""), e = toMin(r["end"] | "");
        if (s >= 0 && e >= 0 && now >= s && now < e) return r;
    }
    return JsonObjectConst();
}

// 자율 상태 판단. 우선순위: 예약(최우선) > 시험기간 > 기본 시간표.
//   기본: 슬롯 안+mm<50 → 수업중(1), 슬롯 안+mm≥50 → 쉬는시간(2), 슬롯 밖 → 빈강의실(4).
static uint8_t determineLayout(uint8_t day, uint8_t hh, uint8_t mm) {
    if (!scheduleLoaded) return 4;
    int now = hh * 60 + mm;

    // 1) 예약 → 유형 레이아웃
    JsonObjectConst resv = activeReservation(now);
    if (!resv.isNull()) return typeToLayout(resv["type"] | "휴강");

    JsonArrayConst slots = scheduleDoc["schedule"][dayKey(day)];
    int curIdx = findCurSlot(slots, now);

    // 2) 시험기간(오늘이 기간 내) & 슬롯 안 → 시험중
    char today[11]; todayStr(today, sizeof(today));
    if (today[0] && curIdx >= 0) {
        for (JsonObjectConst e : examDoc.as<JsonArrayConst>()) {
            if (strcmp(today, e["date_start"] | "") >= 0 &&
                strcmp(today, e["date_end"]   | "") <= 0)
                return 5;
        }
    }

    // 3) 기본 시간표
    if (curIdx < 0) return 4;
    return (mm >= 50) ? 2 : 1;
}

// layout=0 → determineLayout 으로 자체 산출(자율). 0 외 값은 override(CMD_UPDATE 테스트).
static void processUpdate(uint8_t layout, uint8_t day, uint8_t hh, uint8_t mm) {
    if (!scheduleLoaded) {
        Serial.println("시간표 미로드");
        return;
    }
    if (layout == 0) layout = determineLayout(day, hh, mm);

    JsonArrayConst slots = scheduleDoc["schedule"][dayKey(day)];
    int now = hh * 60 + mm;

    // 그날 기본 슬롯 + 오늘 날짜 예약을 시간순으로 합친다(예약도 이전/다음 수업에 표시).
    struct Ev { int s; int e; JsonObjectConst o; };
    Ev evs[40]; int nev = 0;
    for (int i = 0; i < (int)slots.size() && nev < 40; i++) {
        evs[nev++] = { toMin(slots[i]["start"] | ""), toMin(slots[i]["end"] | ""),
                       slots[i].as<JsonObjectConst>() };
    }
    char today[11]; todayStr(today, sizeof(today));
    if (today[0]) {
        for (JsonObjectConst r : reservationDoc.as<JsonArrayConst>()) {
            if (nev >= 40) break;
            if (strcmp(r["date"] | "", today) != 0) continue;
            evs[nev++] = { toMin(r["start"] | ""), toMin(r["end"] | ""), r };
        }
    }
    // start 기준 삽입정렬(항목 적음)
    for (int i = 1; i < nev; i++) {
        Ev key = evs[i]; int j = i - 1;
        while (j >= 0 && evs[j].s > key.s) { evs[j + 1] = evs[j]; j--; }
        evs[j + 1] = key;
    }

    int curIdx = -1, prevIdx = -1, nextIdx = -1;
    for (int i = 0; i < nev; i++) {
        if (evs[i].s >= 0 && evs[i].e >= 0 && now >= evs[i].s && now < evs[i].e) curIdx = i;
        if (evs[i].e >= 0 && evs[i].e <= now) prevIdx = i;          // now 이전에 끝난 마지막
    }
    for (int i = 0; i < nev; i++) {
        if (evs[i].s > now) { nextIdx = i; break; }                 // now 이후 시작 첫
    }

    auto evAt = [&](int idx) -> JsonObjectConst {
        return (idx >= 0 && idx < nev) ? evs[idx].o : JsonObjectConst();
    };

    JsonObjectConst curSlot      = evAt(curIdx);
    JsonObjectConst prevSlot     = (curIdx > 0)  ? evAt(curIdx - 1) : evAt(prevIdx);
    JsonObjectConst nextSlot     = (curIdx >= 0) ? evAt(curIdx + 1) : evAt(nextIdx);
    JsonObjectConst nextNextSlot = (curIdx >= 0) ? evAt(curIdx + 2) : evAt(nextIdx + 1);

    Serial.printf("[렌더] layout=%d %s %02d:%02d curIdx=%d ev=%d\n",
                  layout, dayKey(day), hh, mm, curIdx, nev);

    renderLayout(layout, curSlot, prevSlot, nextSlot, nextNextSlot);

    Serial.println("렌더링 완료");
}

// 현재 시각 → 요일(월=1..일=7)/시/분. 시계 미설정이면 false.
static bool nowFields(uint8_t* day, uint8_t* hh, uint8_t* mm) {
    if (!g_clockSet) return false;
    time_t t = time(nullptr);
    struct tm lt; localtime_r(&t, &lt);
    *day = (lt.tm_wday == 0) ? 7 : lt.tm_wday;   // tm_wday 0=일 → 7
    *hh  = lt.tm_hour; *mm = lt.tm_min;
    return true;
}

// 자율 렌더: 상태(layout+요일+현재슬롯 시작)가 바뀐 경우에만 렌더(e-Paper 보호)
static void autonomousRender() {
    if (g_mode == SETTING) return;
    uint8_t day, hh, mm;
    if (!nowFields(&day, &hh, &mm)) return;      // 시계 미설정 → 화면 유지
    if (!scheduleLoaded) return;

    int now = hh * 60 + mm;
    JsonArrayConst slots = scheduleDoc["schedule"][dayKey(day)];
    int curIdx   = findCurSlot(slots, now);
    int curStart = (curIdx >= 0) ? toMin(slots[curIdx]["start"] | "") : -1;
    // 활성 예약이 있으면 변화감지 키를 예약 시작(+1000 오프셋)으로 — 예약 전환 시 재렌더 보장
    JsonObjectConst resv = activeReservation(now);
    if (!resv.isNull()) curStart = 1000 + toMin(resv["start"] | "");
    uint8_t layout = determineLayout(day, hh, mm);

    if (layout == g_renderLayout && day == g_renderDay && curStart == g_renderCurStart)
        return;                                  // 상태 불변 → 스킵

    g_renderLayout = layout; g_renderDay = day; g_renderCurStart = curStart;
    Serial.printf("[자율] %s %02d:%02d → layout=%d\n", dayKey(day), hh, mm, layout);
    processUpdate(layout, day, hh, mm);
}

// epoch(UTC) 로 시계 설정 → KST. 첫 설정 시 자율 렌더 시작.
static void setClock(uint32_t epoch) {
    static bool tzInit = false;
    if (!tzInit) { setenv("TZ", "KST-9", 1); tzset(); tzInit = true; }
    struct timeval tv = { (time_t)epoch, 0 };
    settimeofday(&tv, nullptr);
    g_clockSet = true;
    time_t t = time(nullptr); struct tm lt; localtime_r(&t, &lt);
    Serial.printf("[TIME] set %04d-%02d-%02d %02d:%02d:%02d\n",
                  lt.tm_year + 1900, lt.tm_mon + 1, lt.tm_mday,
                  lt.tm_hour, lt.tm_min, lt.tm_sec);
    // 강제 리셋 안 함: 첫 동기는 g_renderLayout 초기값(-1)이 렌더, 이후 시간동기는
    // 상태 불변이면 autonomousRender가 스킵(e-Paper 보호).
    autonomousRender();
}

// ════════════════════════════════════════════════════════════
// 시간표 로드
// ════════════════════════════════════════════════════════════

static bool loadSchedule() {
    if (!SPIFFS.exists("/schedule.json")) {
        Serial.println("schedule.json 없음");
        return false;
    }
    File f = SPIFFS.open("/schedule.json", "r");
    if (!f) { Serial.println("파일 열기 실패"); return false; }

    DeserializationError err = deserializeJson(scheduleDoc, f);
    f.close();

    if (err) {
        Serial.printf("JSON 파싱 오류: %s\n", err.c_str());
        return false;
    }
    Serial.printf("시간표 로드: room=%s\n", scheduleDoc["room"] | "?");
    return true;
}

// SPIFFS JSON 배열 파일 → doc (없거나 오류면 빈 배열). 예약·시험기간 공용.
static void loadJsonArray(const char* path, JsonDocument& doc) {
    doc.clear();
    if (SPIFFS.exists(path)) {
        File f = SPIFFS.open(path, "r");
        if (f) {
            if (deserializeJson(doc, f)) doc.clear();
            f.close();
        }
    }
    if (!doc.is<JsonArray>()) doc.to<JsonArray>();   // 항상 배열 보장
}

static void loadReservations() {
    loadJsonArray("/reservations.json", reservationDoc);
    Serial.printf("예약 로드: %u건\n", (unsigned)reservationDoc.as<JsonArrayConst>().size());
}

static void loadExams() {
    loadJsonArray("/exam_periods.json", examDoc);
    Serial.printf("시험기간 로드: %u건\n", (unsigned)examDoc.as<JsonArrayConst>().size());
}

// 지난 항목 정리: 예약(date<오늘) / 시험기간(date_end<오늘) 제거 후 SPIFFS 재기록.
// 시계 미설정이면 무동작. 부팅 후 첫 동기 시 + 매 자정(날짜 변경)에 호출된다.
static void cleanOldEntries() {
    char today[11]; todayStr(today, sizeof(today));
    if (!today[0]) return;

    JsonArray rv = reservationDoc.as<JsonArray>();
    bool rvChanged = false;
    for (int i = (int)rv.size() - 1; i >= 0; i--) {
        if (strcmp(rv[i]["date"] | "", today) < 0) { rv.remove(i); rvChanged = true; }
    }
    if (rvChanged) {
        File f = SPIFFS.open("/reservations.json", "w");
        if (f) { serializeJson(reservationDoc, f); f.close(); }
        Serial.printf("[정리] 지난 예약 삭제 → %u건 남음\n", (unsigned)rv.size());
    }

    JsonArray ex = examDoc.as<JsonArray>();
    bool exChanged = false;
    for (int i = (int)ex.size() - 1; i >= 0; i--) {
        if (strcmp(ex[i]["date_end"] | "", today) < 0) { ex.remove(i); exChanged = true; }
    }
    if (exChanged) {
        File f = SPIFFS.open("/exam_periods.json", "w");
        if (f) { serializeJson(examDoc, f); f.close(); }
        Serial.printf("[정리] 지난 시험기간 삭제 → %u건 남음\n", (unsigned)ex.size());
    }
}

// ════════════════════════════════════════════════════════════
// 설정 버튼 / 모드 전환
// ════════════════════════════════════════════════════════════

static void onModeChange();   // 전방 선언 (Task 7에서 최종 정의)

// NVS에서 설정 로드 후 식별자 문자열 재계산
static void recomputeIdentifier() {
    uint8_t mac[6];
    esp_read_mac(mac, ESP_MAC_WIFI_STA);
    makeIdentifier(g_cfgBuilding, g_cfgRoom, g_configured, g_cfgUnit, mac,
                   g_identifier, sizeof(g_identifier));
}

static void loadConfig() {
    g_prefs.begin("cfg", true);                 // 읽기 전용
    g_configured  = g_prefs.getBool("cfgd", false);
    g_cfgBuilding = (char)g_prefs.getUChar("bld", 'E');
    g_cfgRoom     = g_prefs.getUShort("room", 0);
    g_cfgUnit     = g_prefs.getUChar("unit", 1);
    if (g_cfgUnit < 1) g_cfgUnit = 1;
    g_prefs.end();
    recomputeIdentifier();
}

static void saveConfig(char building, uint16_t room, uint8_t unit = 1) {
    g_prefs.begin("cfg", false);                // 쓰기
    g_prefs.putBool("cfgd", true);
    g_prefs.putUChar("bld", (uint8_t)building);
    g_prefs.putUShort("room", room);
    g_prefs.putUChar("unit", unit < 1 ? 1 : unit);
    g_prefs.end();
    g_cfgBuilding = building;
    g_cfgRoom     = room;
    g_cfgUnit     = unit < 1 ? 1 : unit;
    g_configured  = true;
    recomputeIdentifier();
}

// "설정모드" 대형 이미지 + BLE 광고명(글리프) + 상태줄(한글 폰트)
static void drawSetupScreen(const char* statusLine) {
    char advName[24];
    snprintf(advName, sizeof(advName), "ePaper-%s", g_identifier);

    const int16_t MARGIN = 40;

    display.setFullWindow();
    display.firstPage();
    do {
        display.fillScreen(GxEPD_WHITE);
        // 제목: "설정모드" 대형 비트맵 (좌상단)
        display.drawBitmap(MARGIN, 70, SI_SEOLJEONG_bmp,
                           SI_SEOLJEONG_W, SI_SEOLJEONG_H, GxEPD_RED);
        // BLE 광고명: 비례폭 ASCII 글리프
        drawAsciiStr(advName, MARGIN, 220, 800 - MARGIN, GxEPD_BLACK);
        // 상태줄: 한글 비트맵 폰트 (하단)
        ngPrintLine(display, statusLine, MARGIN, 430, 800 - MARGIN, GxEPD_BLACK);
    } while (display.nextPage());
}

static void drawWaitingScreen() {
    // 제목: "대기중" 대형 비트맵을 화면 중앙에 배치 (식별자 없음)
    const int16_t x = (800 - (int16_t)SI_DAEGI_W) / 2;
    const int16_t y = (480 - (int16_t)SI_DAEGI_H) / 2;
    display.setFullWindow();
    display.firstPage();
    do {
        display.fillScreen(GxEPD_WHITE);
        display.drawBitmap(x, y, SI_DAEGI_bmp,
                           SI_DAEGI_W, SI_DAEGI_H, GxEPD_BLACK);
    } while (display.nextPage());
}

static void restoreOperationScreen() {
    g_renderLayout = -1;                           // 강제 재평가
    if (g_clockSet)            autonomousRender();
    else if (g_hasLayout)      processUpdate(g_lastLayout, g_lastDay, g_lastHH, g_lastMM);
    else                       drawWaitingScreen();
}

// Info 특성 7B: [configured][building][room_H][room_L][unit][fw_ver][lastErr]
static void updateInfo(uint8_t lastErr) {
    uint8_t b[7];
    b[0] = g_configured ? 1 : 0;
    b[1] = g_configured ? (uint8_t)g_cfgBuilding : 0;
    b[2] = (uint8_t)(g_cfgRoom >> 8);
    b[3] = (uint8_t)(g_cfgRoom & 0xFF);
    b[4] = g_cfgUnit;
    b[5] = FW_VER;
    b[6] = lastErr;
    if (g_infoChar) {
        g_infoChar->setValue(b, 7);
        g_infoChar->notify();
    }
}

class CmdCallbacks : public NimBLECharacteristicCallbacks {
    void onWrite(NimBLECharacteristic* c) override {
        std::string v = c->getValue();
        const uint8_t* p = (const uint8_t*)v.data();
        int n = (int)v.size();

        if (n >= 5 && p[0] == CMD_SET_TIME) {                // 초기설정 시 시각 기록
            uint32_t epoch = ((uint32_t)p[1] << 24) | ((uint32_t)p[2] << 16)
                           | ((uint32_t)p[3] << 8) | p[4];
            setClock(epoch);
            Serial.println("[BLE] SET_TIME ok");
            return;
        }

        if (n >= 1 && p[0] == CMD_TEST_RENDER) {             // 현재 상태 강제 렌더(미리보기)
            g_pendingTestRender = true;                       // 렌더는 loop()에서(콜백 블로킹 방지)
            Serial.println("[BLE] TEST_RENDER 예약");
            return;
        }

        SetRoom sr;
        CmdResult r = parseSetRoom(p, n, &sr);
        if (r == CMD_OK) {
            saveConfig(sr.building, sr.room, sr.unit);
            Serial.printf("[BLE] SET_ROOM ok -> %s (unit %u)\n", g_identifier, sr.unit);
            updateInfo(0);   // 안내 렌더는 생략 — 최종 TEST_RENDER에서 한 번만 그린다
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

// ─── schedule.json BLE 업로드 ───────────────────────────────
// 결과 코드(SCHED 노티 1B): 0x00 ok / 0x01 bad json / 0x02 too big
//                          / 0x03 len mismatch / 0x04 begin-ack

static void notifySched(uint8_t code) {
    if (g_schedChar) {
        g_schedChar->setValue(&code, 1);
        g_schedChar->notify();
    }
}

// 업로드된 schedule.json의 building/room으로 정체성 자동 반영 (유효할 때만)
static void applyIdentityFromSchedule() {
    const char* b = scheduleDoc["building"] | "";
    const char* r = scheduleDoc["room"]     | "";
    if (!b[0] || !r[0]) return;
    char     bc = b[0];
    uint16_t rm = (uint16_t)atoi(r);
    if ((bc == 'E' || bc == 'A' || bc == 'S' || bc == 'M') && rm >= 1 && rm <= 9999) {
        saveConfig(bc, rm, g_cfgUnit);    // 유닛 유지, NVS 저장 + recomputeIdentifier
        Serial.printf("[BLE] 정체성 반영 -> %s\n", g_identifier);
    }
}

// 조립 완료 버퍼를 검증 → SPIFFS 기록 → 재로드 → 정체성 반영
static uint8_t commitSchedule() {
    if (g_schedRecv != g_schedExpected) return 0x03;

    JsonDocument tmp;                                  // 검증용 임시 파싱
    if (deserializeJson(tmp, g_schedBuf, g_schedRecv)) return 0x01;

    File f = SPIFFS.open("/schedule.json", "w");       // 검증 통과 후에만 기록
    if (!f) return 0x01;
    f.write(g_schedBuf, g_schedRecv);
    f.close();

    scheduleLoaded = loadSchedule();
    applyIdentityFromSchedule();
    return 0x00;
}

class SchedCallbacks : public NimBLECharacteristicCallbacks {
    void onWrite(NimBLECharacteristic* c) override {
        std::string v = c->getValue();
        const uint8_t* p = (const uint8_t*)v.data();
        int n = (int)v.size();
        if (n < 1) return;

        if (p[0] == SCH_OP_BEGIN && n >= 3) {
            g_schedExpected = ((uint16_t)p[1] << 8) | p[2];
            g_schedRecv     = 0;
            if (g_schedExpected == 0 || g_schedExpected > SCHED_BUF) {
                notifySched(0x02);                     // too big / 잘못된 길이
                g_schedExpected = 0;
                return;
            }
            Serial.printf("[BLE] 시간표 수신 시작: %u bytes\n", g_schedExpected);
            notifySched(0x04);                         // begin-ack
        } else if (p[0] == SCH_OP_DATA) {
            int dlen = n - 1;
            if (g_schedExpected == 0) return;          // BEGIN 없이 온 DATA 무시
            if ((int)g_schedRecv + dlen > SCHED_BUF) {
                notifySched(0x02);
                g_schedExpected = 0;
                return;
            }
            memcpy(g_schedBuf + g_schedRecv, p + 1, dlen);
            g_schedRecv += dlen;

            if (g_schedRecv >= g_schedExpected) {       // 완료 → 커밋
                uint8_t res = commitSchedule();
                Serial.printf("[BLE] 시간표 커밋 결과=0x%02X\n", res);
                notifySched(res);
                if (res == 0x00) {
                    updateInfo(0);   // 안내 렌더 생략 — 최종 TEST_RENDER에서 한 번만 그린다
                }
                g_schedExpected = 0;
                g_schedRecv     = 0;
            }
        }
    }
};

// 연결이 끊겨도 설정모드면 광고를 재개해 폰이 곧바로 재연결할 수 있게 한다.
// (NimBLE는 disconnect 후 자동 재광고하지 않음 — 끊김 후 복구 불가 방지)
class ServerCallbacks : public NimBLEServerCallbacks {
    void onDisconnect(NimBLEServer* p) override {
        Serial.println("[BLE] 연결 해제");
        if (g_mode == SETTING) {
            NimBLEDevice::getAdvertising()->start();
            Serial.println("[BLE] 광고 재개");
        }
    }
};

static void startBle() {
    char advName[24];
    snprintf(advName, sizeof(advName), "ePaper-%s", g_identifier);

    if (!g_bleInited) {
        NimBLEDevice::init(advName);
        NimBLEDevice::setMTU(247);          // 청크당 ~244B → 업로드 쓰기 횟수 감소
        g_bleServer = NimBLEDevice::createServer();
        g_bleServer->setCallbacks(new ServerCallbacks());
        NimBLEService* svc = g_bleServer->createService(SVC_UUID);

        g_infoChar = svc->createCharacteristic(
            INFO_UUID, NIMBLE_PROPERTY::READ | NIMBLE_PROPERTY::NOTIFY);
        NimBLECharacteristic* cmdChar = svc->createCharacteristic(
            CMD_UUID, NIMBLE_PROPERTY::WRITE);
        cmdChar->setCallbacks(new CmdCallbacks());

        g_schedChar = svc->createCharacteristic(
            SCHED_UUID, NIMBLE_PROPERTY::WRITE | NIMBLE_PROPERTY::NOTIFY);
        g_schedChar->setCallbacks(new SchedCallbacks());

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

// 버튼을 폴링하며 falling edge(눌림)에서 모드를 토글. 10초 락아웃 적용.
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

// ════════════════════════════════════════════════════════════
// LoRa 스케줄 수정 (운영 중 schedule.json 패치)
// ════════════════════════════════════════════════════════════

// CRC-8/SMBus (poly 0x07, init 0x00) — 서버 파이썬과 동일 다항식
static uint8_t crc8(const uint8_t* d, int n) {
    uint8_t c = 0x00;
    for (int i = 0; i < n; i++) {
        c ^= d[i];
        for (int b = 0; b < 8; b++)
            c = (c & 0x80) ? (uint8_t)((c << 1) ^ 0x07) : (uint8_t)(c << 1);
    }
    return c;
}

static const char* slotTypeStr(uint8_t t) {
    return (t == SLOT_TYPE_EXAM) ? "시험" : "수업";
}

// scheduleDoc → SPIFFS /schedule.json 직렬화 기록
static bool saveSchedule() {
    File f = SPIFFS.open("/schedule.json", "w");
    if (!f) { Serial.println("[LoRa] schedule.json 쓰기 실패"); return false; }
    size_t n = serializeJson(scheduleDoc, f);
    f.close();
    return n > 0;
}

// 해당 요일 배열을 start 정렬 유지하며 재구성.
//   matchStart 와 같은 start 슬롯은 제거(삭제/대체 공통).
//   insert=true 면 정렬 위치에 새 슬롯 삽입.
// 모든 문자열은 String()으로 복사해 tmp가 scheduleDoc 메모리를 참조하지 않게 한다.
static void rebuildDay(uint8_t day, int matchStart, bool insert,
                       const char* startStr, const char* endStr,
                       const char* subj, const char* prof, const char* typeStr) {
    const char* dk = dayKey(day);
    JsonDocument tmp;
    JsonArray out = tmp.to<JsonArray>();
    JsonArrayConst src = scheduleDoc["schedule"][dk].as<JsonArrayConst>();
    bool placed = false;

    auto addNew = [&]() {
        JsonObject ns = out.add<JsonObject>();
        ns["start"]     = String(startStr);
        ns["end"]       = String(endStr);
        ns["subject"]   = String(subj);
        ns["professor"] = String(prof);
        ns["type"]      = String(typeStr);
    };

    if (!src.isNull()) {
        for (JsonObjectConst s : src) {
            int st = toMin(s["start"] | "");
            if (st == matchStart) continue;                  // 동일 start 제거
            if (insert && !placed && st > matchStart) { addNew(); placed = true; }
            JsonObject c = out.add<JsonObject>();
            c["start"]     = String(s["start"]     | "");
            c["end"]       = String(s["end"]       | "");
            c["subject"]   = String(s["subject"]   | "");
            c["professor"] = String(s["professor"] | "");
            c["type"]      = String(s["type"]      | "수업");
        }
    }
    if (insert && !placed) addNew();

    scheduleDoc["schedule"][dk] = out;                       // tmp 소유 문자열을 깊은 복사
}

// ESP→서버 ACK 송신 (라우팅 헤더 + ACK 프레임). unit 포함으로 같은 호수 2대 구분.
static void sendLoraAck(uint8_t txn, uint8_t status, uint8_t detail) {
    uint8_t pkt[11];
    int i = 0;
    pkt[i++] = 0xFF; pkt[i++] = 0xFF; pkt[i++] = 18;         // 라우팅 헤더(HAT 소비)
    pkt[i++] = CMD_ACK;
    pkt[i++] = (uint8_t)g_cfgBuilding;
    pkt[i++] = (uint8_t)(g_cfgRoom >> 8);
    pkt[i++] = (uint8_t)(g_cfgRoom & 0xFF);
    pkt[i++] = g_cfgUnit;
    pkt[i++] = txn;
    pkt[i++] = status;
    pkt[i++] = detail;
    Serial2.write(pkt, i);
    Serial2.flush();
    Serial.printf("[LoRa] → ACK unit=%u txn=%u status=0x%02X detail=%u\n", g_cfgUnit, txn, status, detail);
}

// 슬롯 패치 프레임 처리: fr = [CMD][len][bld][roomH][roomL][unit][txn][op][day]...[crc8]
static void handleSchedPatch(const uint8_t* fr, int len) {
    if (len < 10) return;                                    // 최소 CLEAR_DAY 길이(unit 포함)
    char     bld  = (char)fr[2];
    uint16_t room = ((uint16_t)fr[3] << 8) | fr[4];
    uint8_t  unit = fr[5];
    uint8_t  txn  = fr[6];

    if (bld != g_cfgBuilding || room != g_cfgRoom || unit != g_cfgUnit) {  // 대상 불일치 → 무응답
        Serial.printf("[LoRa] PATCH 대상 불일치 %c%u#%u (내것 %c%u#%u) 무시\n",
                      bld, room, unit, g_cfgBuilding, g_cfgRoom, g_cfgUnit);
        return;
    }
    if (crc8(fr, len - 1) != fr[len - 1]) {
        Serial.println("[LoRa] PATCH CRC 불일치");
        sendLoraAck(txn, ACK_BAD_CRC, 0);
        return;
    }

    uint8_t op  = fr[7];
    uint8_t day = fr[8];
    if (day < 1 || day > 7) { sendLoraAck(txn, ACK_BAD_JSON, 0); return; }
    const uint8_t* q   = fr + 9;
    const uint8_t* end = fr + (len - 1);                     // crc 제외 경계

    if (op == OP_SET) {
        if (end - q < 6) { sendLoraAck(txn, ACK_BAD_JSON, 0); return; }
        uint8_t sH = q[0], sM = q[1], eH = q[2], eM = q[3], ty = q[4];
        uint8_t subjLen = q[5];
        q += 6;
        if (end - q < subjLen + 1) { sendLoraAck(txn, ACK_BAD_JSON, 0); return; }
        char subj[64]; int sl = subjLen < 63 ? subjLen : 63;
        memcpy(subj, q, sl); subj[sl] = 0; q += subjLen;
        uint8_t profLen = q[0]; q += 1;
        if (end - q < profLen) { sendLoraAck(txn, ACK_BAD_JSON, 0); return; }
        char prof[48]; int pl = profLen < 47 ? profLen : 47;
        memcpy(prof, q, pl); prof[pl] = 0;

        char startStr[6], endStr[6];
        snprintf(startStr, sizeof(startStr), "%02u:%02u", sH, sM);
        snprintf(endStr,   sizeof(endStr),   "%02u:%02u", eH, eM);
        rebuildDay(day, sH * 60 + sM, true, startStr, endStr, subj, prof, slotTypeStr(ty));
        Serial.printf("[LoRa] PATCH SET %s %s-%s %s/%s\n",
                      dayKey(day), startStr, endStr, subj, prof);

    } else if (op == OP_DEL) {
        if (end - q < 2) { sendLoraAck(txn, ACK_BAD_JSON, 0); return; }
        uint8_t sH = q[0], sM = q[1];
        rebuildDay(day, sH * 60 + sM, false, "", "", "", "", "수업");
        Serial.printf("[LoRa] PATCH DEL %s %02u:%02u\n", dayKey(day), sH, sM);

    } else if (op == OP_CLEAR_DAY) {
        scheduleDoc["schedule"][dayKey(day)].to<JsonArray>();   // 빈 배열
        Serial.printf("[LoRa] PATCH CLEAR %s\n", dayKey(day));

    } else {
        sendLoraAck(txn, ACK_BAD_JSON, 0);
        return;
    }

    if (!saveSchedule()) { sendLoraAck(txn, ACK_BAD_JSON, 0); return; }
    scheduleLoaded = loadSchedule();
    sendLoraAck(txn, ACK_OK, 0);                             // 렌더 전에 ACK

    g_renderLayout = -1;                                     // 스케줄 변경 → 강제 재렌더
    if (g_clockSet)            autonomousRender();
    else if (g_hasLayout)      processUpdate(g_lastLayout, g_lastDay, g_lastHH, g_lastMM);
}

// 재조립된 JSON 파일(예약/시험기간)을 검증 후 SPIFFS 기록 → 재로드 → ACK → 재렌더.
static void commitChunkFile(uint8_t kind, uint8_t txn) {
    JsonDocument tmp;                                        // 검증용 파싱
    DeserializationError de = deserializeJson(tmp, g_schedBuf, g_chunkLen);
    if (de) {
        Serial.printf("[LoRa] 청크 JSON 파싱 실패: %s (len=%u)\n", de.c_str(), g_chunkLen);
        sendLoraAck(txn, ACK_BAD_JSON, 0); return;
    }
    const char* path = (kind == 1) ? "/reservations.json" : "/exam_periods.json";
    File f = SPIFFS.open(path, "w");
    if (!f) { sendLoraAck(txn, ACK_BAD_JSON, 0); return; }
    f.write(g_schedBuf, g_chunkLen);
    f.close();
    if (kind == 1) loadReservations(); else loadExams();
    Serial.printf("[LoRa] %s 수신 완료 %u bytes\n", path, g_chunkLen);
    sendLoraAck(txn, ACK_OK, 0);                             // 렌더 전 ACK
    g_renderLayout = -1;
    if (g_clockSet) autonomousRender();
}

// 청크 시작: fr=[CMD_BEGIN][len][bld][rH][rL][unit][txn][kind][totalH][totalL][nChunks][crc]
//   kind: 0=완성 패치 프레임, 1=reservations.json, 2=exam_periods.json
//   totalLen 2바이트(uint16) — payload>255B(한글 예약 다건) 대응. unit=대상 유닛
static void handleSchedBegin(const uint8_t* fr, int len) {
    if (len < 12) return;
    char     bld  = (char)fr[2];
    uint16_t room = ((uint16_t)fr[3] << 8) | fr[4];
    uint8_t  unit = fr[5];
    uint8_t  txn  = fr[6];
    if (bld != g_cfgBuilding || room != g_cfgRoom || unit != g_cfgUnit) return;  // 대상 불일치 → 무응답
    if (crc8(fr, len - 1) != fr[len - 1]) { sendLoraAck(txn, ACK_BAD_CRC, 0); return; }

    uint8_t  kind     = fr[7];
    uint16_t totalLen = ((uint16_t)fr[8] << 8) | fr[9];      // 2바이트
    uint8_t  nChunks  = fr[10];
    if (totalLen == 0 || totalLen > SCHED_BUF || nChunks == 0 || nChunks > 32 || kind > 2) {
        sendLoraAck(txn, ACK_BAD_JSON, 0); return;
    }
    g_chunkActive = true; g_chunkTxn = txn; g_chunkKind = kind;
    g_chunkN = nChunks;   g_chunkLen = totalLen; g_chunkMask = 0;
    Serial.printf("[LoRa] BEGIN txn=%u kind=%u total=%u n=%u\n", txn, kind, totalLen, nChunks);
    sendLoraAck(txn, ACK_BEGIN, nChunks);
}

// 청크 데이터 프레임: fr=[CMD_DATA][len][txn][seq][payload…][crc]
static void handleSchedData(const uint8_t* fr, int len) {
    if (len < 5) return;
    uint8_t txn = fr[2];
    uint8_t seq = fr[3];
    if (!g_chunkActive || txn != g_chunkTxn) return;         // 세션 없음/불일치 → 무시
    if (crc8(fr, len - 1) != fr[len - 1]) { sendLoraAck(txn, ACK_BAD_CRC, seq); return; }

    int payloadLen = len - 1 - 4;                            // len - crc - [cmd,len,txn,seq]
    int off = (int)seq * CHUNK_PAYLOAD;
    if (seq >= g_chunkN || off + payloadLen > SCHED_BUF) {
        sendLoraAck(txn, ACK_BAD_JSON, seq); return;
    }
    memcpy(g_schedBuf + off, fr + 4, payloadLen);
    g_chunkMask |= (1u << seq);

    uint32_t full = (g_chunkN >= 32) ? 0xFFFFFFFFu : ((1u << g_chunkN) - 1);
    if ((g_chunkMask & full) == full) {                      // 전부 수신 → 재조립 완료
        g_chunkActive = false;
        Serial.printf("[LoRa] 청크 완료 kind=%u %u bytes\n", g_chunkKind, g_chunkLen);
        if (g_chunkKind == 0) handleSchedPatch(g_schedBuf, g_chunkLen);  // 패치 프레임
        else                  commitChunkFile(g_chunkKind, g_chunkTxn);  // 예약/시험기간 파일
    } else {
        sendLoraAck(txn, ACK_DATA, seq);                     // 청크 수신 확인(서버 stop-and-wait)
    }
}

// Serial2 RX 버퍼에 남은 잔여 바이트 정리 (깨진 프레임 후 오정렬 방지)
static void drainSerial2() {
    unsigned long t = millis();
    while (millis() - t < 60) {
        if (Serial2.available()) { Serial2.read(); t = millis(); }
    }
}

// LoRa HAT 전체 설정을 자동으로 맞춘다(server/tools/config_hat.py 와 1:1 동일).
// 레지스터 9바이트(0x00부터): addr0/netid0 / REG0=0x62(UART9600+air2400) /
//   REG1=0xE0(버퍼240+파워22) / REG2=0x12(868MHz) / REG3=0x43(RSSI off, 고정전송) / crypt0.
// 고정전송(REG3) 자동 적용이 핵심: 공장초기 HAT은 투명전송이라 라우팅 헤더가 공중으로 새서
//   ACK가 깨진다 → 이 값을 박아야 "꽂고 main.cpp만 올리면" 송수신이 된다.
// 멱등: 읽어서 이미 같으면 생략, 다르면 전체 쓰고 검증. 설정모드 M0=LOW,M1=HIGH → 완료 후 전송모드 복귀.
// 전제: ESP↔HAT UART가 9600이어야 통신 가능(EBYTE 공장기본=9600). 과거 다른 UART로 바꿔둔 HAT은
//   1회 config_hat.py로 9600 복구 필요.
static const uint8_t LORA_CFG[9] = {0x00,0x00,0x00,0x62,0xE0,0x12,0x43,0x00,0x00};

static void configureLoraHat() {
    digitalWrite(LORA_M0, LOW);
    digitalWrite(LORA_M1, HIGH);
    delay(150);

    while (Serial2.available()) Serial2.read();
    const uint8_t rd[3] = {0xC1, 0x00, 0x09};       // 9개 레지스터 읽기
    Serial2.write(rd, 3); Serial2.flush();

    uint8_t r[24]; int n = 0; unsigned long t0 = millis();
    while (millis() - t0 < 400 && n < (int)sizeof(r))
        if (Serial2.available()) r[n++] = Serial2.read();

    if (n >= 12 && r[0] == 0xC1) {
        bool match = true;
        for (int i = 0; i < 9; i++) if (r[3 + i] != LORA_CFG[i]) match = false;
        Serial.printf("[HAT] 현재 레지스터 %02X %02X %02X %02X %02X %02X %02X %02X %02X\n",
                      r[3],r[4],r[5],r[6],r[7],r[8],r[9],r[10],r[11]);
        if (match) {
            Serial.println("[HAT] 설정 일치 — 생략");
        } else {
            uint8_t w[12] = {0xC0,0x00,0x09,
                             LORA_CFG[0],LORA_CFG[1],LORA_CFG[2],LORA_CFG[3],LORA_CFG[4],
                             LORA_CFG[5],LORA_CFG[6],LORA_CFG[7],LORA_CFG[8]};
            while (Serial2.available()) Serial2.read();
            Serial2.write(w, 12); Serial2.flush();
            delay(250);
            uint8_t v[24]; int m = 0; t0 = millis();
            while (millis() - t0 < 400 && m < (int)sizeof(v))
                if (Serial2.available()) v[m++] = Serial2.read();
            bool ok = (m >= 12 && v[0] == 0xC1);
            if (ok) for (int i = 0; i < 9; i++) if (v[3 + i] != LORA_CFG[i]) ok = false;
            Serial.printf("[HAT] 전체 설정 적용 (응답 %d B) — %s\n", m, ok ? "검증 OK" : "검증 실패");
        }
    } else {
        Serial.printf("[HAT] 설정 읽기 실패(n=%d) — 배선/UART(9600) 확인\n", n);
    }

    digitalWrite(LORA_M1, LOW);                      // 전송 모드 복귀
    delay(150);
    while (Serial2.available()) Serial2.read();
}

// ════════════════════════════════════════════════════════════
// setup / loop
// ════════════════════════════════════════════════════════════

void setup() {
    Serial.begin(115200);
    pinMode(BTN_PIN, INPUT_PULLUP);

    // LoRa HAT을 전송모드로 고정 (M0=LOW, M1=LOW) — 점퍼 대신 GPIO 배선
    pinMode(LORA_M0, OUTPUT); digitalWrite(LORA_M0, LOW);
    pinMode(LORA_M1, OUTPUT); digitalWrite(LORA_M1, LOW);

    if (!SPIFFS.begin(true))
        Serial.println("SPIFFS 마운트 실패");

    loadConfig();
    Serial.printf("[CFG] identifier=%s configured=%d\n", g_identifier, g_configured);

    scheduleLoaded = loadSchedule();
    loadReservations();
    loadExams();

    Serial2.setRxBufferSize(512);                 // 240B급 스케줄 패킷 대비 확대
    Serial2.begin(LORA_BAUD, SERIAL_8N1, LORA_RX, LORA_TX);
    Serial2.setTimeout(4000);                     // 공중 속도(~88B/s)로 느리게 도착 → 넉넉히
    configureLoraHat();                           // HAT 서브패킷=240 자동 설정(한글 패치 단일 프레임)
    Serial.println("LoRa UART 초기화 완료");

    SPI.begin(EPD_SCK, -1, EPD_MOSI, EPD_CS);
    display.init(115200);
    display.setRotation(0);
    Serial.println("준비 완료 — LoRa 대기 중...");
}

void loop() {
    handleButton();

    // BLE 콜백이 예약한 테스트 렌더 처리(콜백 블로킹 방지). 설정모드에서도 동작해야 하므로
    // SETTING early-return 보다 위에 둔다.
    if (g_pendingTestRender) {
        g_pendingTestRender = false;
        uint8_t day, hh, mm;
        if (nowFields(&day, &hh, &mm)) {
            g_renderLayout = -1;
            processUpdate(0, day, hh, mm);
            Serial.println("[BLE] TEST_RENDER 처리");
        } else {
            Serial.println("[BLE] TEST_RENDER 무시(시계 미설정)");
        }
    }

    if (g_mode == SETTING) return;    // 설정모드에선 LoRa 무시

    // 자율 렌더 tick — 시계 설정 시, 상태 변화 시에만 렌더(20초 주기)
    if (g_clockSet && millis() - g_lastTick > 20000) {
        g_lastTick = millis();
        // 날짜가 바뀌면(부팅 후 첫 동기 포함) 지난 예약/시험기간 정리
        static char g_lastCleanupDate[11] = "";
        char today[11]; todayStr(today, sizeof(today));
        if (today[0] && strcmp(today, g_lastCleanupDate) != 0) {
            cleanOldEntries();
            strncpy(g_lastCleanupDate, today, sizeof(g_lastCleanupDate));
        }
        autonomousRender();
    }

    if (Serial2.available() <= 0) return;

    // 첫 바이트 = CMD. 이후는 CMD별 길이 프레이밍으로 누적 수신
    // (공중 속도가 느려 한 패킷이 수백 ms~수 초에 걸쳐 도착하므로 readBytes 타임아웃에 의존).
    uint8_t cmd;
    if (Serial2.readBytes(&cmd, 1) < 1) return;

    if (cmd == CMD_UPDATE) {                       // [layout][day][hh][mm] (4B)
        uint8_t r[4];
        if (Serial2.readBytes(r, 4) < 4) { Serial.println("[LoRa] UPDATE 짧음"); return; }
        Serial.printf("[LoRa] UPDATE LAYOUT=%d DAY=%d %02d:%02d\n", r[0], r[1], r[2], r[3]);
        g_hasLayout  = true;
        g_lastLayout = r[0]; g_lastDay = r[1];
        g_lastHH     = r[2]; g_lastMM  = r[3];
        processUpdate(r[0], r[1], r[2], r[3]);
        return;
    }

    if (cmd == CMD_TIME) {                         // [epoch_4B big-endian] 브로드캐스트
        uint8_t r[4];
        if (Serial2.readBytes(r, 4) < 4) { Serial.println("[LoRa] TIME 짧음"); return; }
        uint32_t epoch = ((uint32_t)r[0] << 24) | ((uint32_t)r[1] << 16)
                       | ((uint32_t)r[2] << 8) | r[3];
        setClock(epoch);
        return;
    }

    if (cmd == CMD_SCHED_PATCH || cmd == CMD_SCHED_BEGIN || cmd == CMD_SCHED_DATA) {
        uint8_t lenByte;
        if (Serial2.readBytes(&lenByte, 1) < 1) return;
        int total = lenByte;
        if (total < 3 || total > 240) { Serial.printf("[LoRa] len 이상=%d\n", total); return; }

        static uint8_t fr[256];
        fr[0] = cmd; fr[1] = lenByte;
        int need = total - 2;
        int got  = Serial2.readBytes(fr + 2, need);
        if (got < need) {
            Serial.printf("[LoRa] 프레임 미완성 %d/%d\n", got, need);
            drainSerial2();                        // 잔여 바이트 정리(오정렬 방지)
            return;
        }

        if      (cmd == CMD_SCHED_PATCH) handleSchedPatch(fr, total);
        else if (cmd == CMD_SCHED_BEGIN) handleSchedBegin(fr, total);
        else if (cmd == CMD_SCHED_DATA)  handleSchedData(fr, total);
        drainSerial2();
        return;
    }

    Serial.printf("[LoRa] 알 수 없는 CMD=0x%02X — 버퍼 비움\n", cmd);
    drainSerial2();
}

static void onModeChange() {
    if (g_mode == SETTING) {
        startBle();
        drawSetupScreen("BLE 연결 대기 중...");
    } else {
        stopBle();
        restoreOperationScreen();
    }
}
