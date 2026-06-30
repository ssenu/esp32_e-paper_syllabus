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

// ─── LoRa 명령 ──────────────────────────────────────────────
#define CMD_UPDATE 0x01   // [LAYOUT][요일][HH][MM]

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
// layout: 1=수업중(RED)  2=쉬는시간  3=휴강  4=빈강의실  5=시험중(RED)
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

static void processUpdate(uint8_t layout, uint8_t day, uint8_t hh, uint8_t mm) {
    if (!scheduleLoaded) {
        Serial.println("시간표 미로드");
        return;
    }

    JsonArrayConst slots = scheduleDoc["schedule"][dayKey(day)];
    int now = hh * 60 + mm;

    int curIdx = -1;
    for (int i = 0; i < (int)slots.size(); i++) {
        int s = toMin(slots[i]["start"] | "");
        int e = toMin(slots[i]["end"]   | "");
        if (s >= 0 && e >= 0 && now >= s && now < e) { curIdx = i; break; }
    }

    int prevByTime = -1, nextByTime = -1;
    for (int i = 0; i < (int)slots.size(); i++) {
        if (toMin(slots[i]["end"] | "") <= now) prevByTime = i;
    }
    for (int i = 0; i < (int)slots.size(); i++) {
        if (toMin(slots[i]["start"] | "") > now) { nextByTime = i; break; }
    }

    auto slotAt = [&](int idx) -> JsonObjectConst {
        return (idx >= 0 && idx < (int)slots.size())
               ? slots[idx].as<JsonObjectConst>() : JsonObjectConst();
    };

    JsonObjectConst curSlot      = slotAt(curIdx);
    JsonObjectConst prevSlot     = (curIdx > 0)  ? slotAt(curIdx - 1)    : slotAt(prevByTime);
    JsonObjectConst nextSlot     = (curIdx >= 0) ? slotAt(curIdx + 1)    : slotAt(nextByTime);
    JsonObjectConst nextNextSlot = (curIdx >= 0) ? slotAt(curIdx + 2)    : slotAt(nextByTime + 1);

    Serial.printf("[렌더] layout=%d %s %02d:%02d curIdx=%d\n",
                  layout, dayKey(day), hh, mm, curIdx);

    renderLayout(layout, curSlot, prevSlot, nextSlot, nextNextSlot);

    Serial.println("렌더링 완료");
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

// ════════════════════════════════════════════════════════════
// setup / loop
// ════════════════════════════════════════════════════════════

void setup() {
    Serial.begin(115200);

    if (!SPIFFS.begin(true))
        Serial.println("SPIFFS 마운트 실패");

    scheduleLoaded = loadSchedule();

    Serial2.setRxBufferSize(256);
    Serial2.begin(LORA_BAUD, SERIAL_8N1, LORA_RX, LORA_TX);
    Serial.println("LoRa UART 초기화 완료");

    SPI.begin(EPD_SCK, -1, EPD_MOSI, EPD_CS);
    display.init(115200);
    display.setRotation(0);
    Serial.println("준비 완료 — LoRa 대기 중...");
}

void loop() {
    if (Serial2.available() > 0) {
        delay(300);

        uint8_t buf[16] = {0};
        int len = Serial2.readBytes(buf, min((int)Serial2.available(), 15));

        Serial.printf("[RAW] %d bytes: ", len);
        for (int i = 0; i < len; i++) Serial.printf("%02X ", buf[i]);
        Serial.println();

        if (len < 5) {
            Serial.println("  -> 패킷 짧음, 무시");
            return;
        }

        uint8_t cmd    = buf[0];
        uint8_t layout = buf[1];
        uint8_t day    = buf[2];
        uint8_t hh     = buf[3];
        uint8_t mm     = buf[4];

        Serial.printf("[LoRa] CMD=0x%02X LAYOUT=%d DAY=%d %02d:%02d\n",
                      cmd, layout, day, hh, mm);

        if (cmd == CMD_UPDATE)
            processUpdate(layout, day, hh, mm);
    }
}
