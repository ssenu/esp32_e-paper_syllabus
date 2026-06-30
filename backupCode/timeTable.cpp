// ============================================================
// 강의실 시간표 e-Paper 디스플레이
// LoRa로 CMD+PAGE 수신 → SPIFFS JSON 로드 → 고정 레이아웃 렌더링
// ============================================================

#include <Arduino.h>
#include <SPI.h>
#include <SPIFFS.h>
#include <GxEPD2_3C.h>
#include <ArduinoJson.h>
#include "fonts/KoreanFont.h"

// ─── e-Paper 핀 (HSPI) ──────────────────────────────────────
#define EPD_BUSY 25
#define EPD_RST  26
#define EPD_DC   27
#define EPD_CS   15
#define EPD_SCK  13
#define EPD_MOSI 14

// ─── LoRa HAT UART ──────────────────────────────────────────
#define LORA_RX   16
#define LORA_TX   17
#define LORA_BAUD 9600

// ─── LoRa 명령 코드 ─────────────────────────────────────────
#define CMD_SHOW_PAGE  0x01
#define CMD_RELOAD     0x03
#define CMD_STATUS_REQ 0x02

// ─── 화면 레이아웃 상수 (800×480) ───────────────────────────
//
//  x=0   x=150   x=470              x=800
//  y=0  +-------+----+---------------+
//       |             |  이전 수업   |
//       |  수업중     |  • 00:00~    |
//       | (RED, 대형) |    과목명    |
//  y=240|             +--------------+
//       |             |  다음 수업   |
//  y=256+------+------+--------------+
//       | 과목명|홈네트워크           |
//  y=330+------+------+              |
//       |담당교수|정필성|              |
//  y=404+------+------+              |
//       |강의시간|12:00~|              |
//  y=480+-------+-----+--------------+

#define X_DIV        470   // 좌/우 패널 구분선 X
#define Y_STATUS_END 256   // 좌측: 상태어 영역 하단 (= 테이블 시작)
#define X_LABEL_END  150   // 테이블 라벨/값 구분선 X
#define Y_ROW2       330   // 테이블 1~2행 사이
#define Y_ROW3       404   // 테이블 2~3행 사이
#define Y_RIGHT_MID  240   // 우측 이전/다음 수업 구분선 Y
#define STATUS_SCALE   4   // 상태어 확대 배율 (4× = 64×64px per char)
#define PAD            8   // 기본 여백

// ─── 디스플레이 ─────────────────────────────────────────────
GxEPD2_3C<GxEPD2_750c_Z08, GxEPD2_750c_Z08::HEIGHT / 2> display(
    GxEPD2_750c_Z08(EPD_CS, EPD_DC, EPD_RST, EPD_BUSY)
);

static int8_t currentPage = 0;

// ════════════════════════════════════════════════════════════
// 폰트 헬퍼
// ════════════════════════════════════════════════════════════

// UTF-8 문자 수 (바이트 수 아님)
static int utf8CharCount(const char* s) {
    int n = 0;
    const uint8_t* p = (const uint8_t*)s;
    while (*p) {
        if      (*p < 0x80)              p++;
        else if ((*p & 0xE0) == 0xC0)   p += 2;
        else if ((*p & 0xF0) == 0xE0)   p += 3;
        else                             p++;
        n++;
    }
    return n;
}

// 한 글자를 scale배 확대 렌더링
static void ngDrawCharScaled(uint32_t cp, int16_t x, int16_t y,
                              uint8_t scale, uint16_t color) {
    int idx = ngIdx(cp);
    if (idx < 0) return;
    uint32_t off = (uint32_t)idx * NG20_BPG;
    for (int row = 0; row < NG20_H; row++) {
        for (int bi = 0; bi < NG20_BPR; bi++) {
            uint8_t b = pgm_read_byte(&NanumGothic20_bitmaps[off + row * NG20_BPR + bi]);
            for (int bit = 0; bit < 8; bit++) {
                int col = bi * 8 + bit;
                if (col < NG20_W && (b & (0x80 >> bit)))
                    display.fillRect(x + col * scale, y + row * scale, scale, scale, color);
            }
        }
    }
}

// UTF-8 문자열을 scale배 확대 + 영역 수평 중앙 정렬 렌더링
static void ngPrintScaledCentered(const char* text,
                                   int16_t areaX, int16_t areaW,
                                   int16_t y, uint8_t scale, uint16_t color) {
    int charW     = NG20_W * scale;
    int nChars    = utf8CharCount(text);
    int16_t totalW = nChars * charW;
    int16_t cx     = areaX + (areaW - totalW) / 2;

    const uint8_t* p = (const uint8_t*)text;
    while (*p) {
        uint32_t cp = ngNextCP(p);
        ngDrawCharScaled(cp, cx, y, scale, color);
        cx += charW;
    }
}

// 굵게 (4방향 오프셋 중첩 — 획 2×2px 두께)
static void ngPrintBold(const char* text, int16_t x, int16_t y,
                         int16_t maxX, uint16_t color = GxEPD_BLACK) {
    ngPrintLine(display, text, x,     y,     maxX, color);
    ngPrintLine(display, text, x + 1, y,     maxX, color);
    ngPrintLine(display, text, x,     y + 1, maxX, color);
    ngPrintLine(display, text, x + 1, y + 1, maxX, color);
}

// ════════════════════════════════════════════════════════════
// 레이아웃 선 그리기
// ════════════════════════════════════════════════════════════
static void drawLayout() {
    // 외곽 테두리
    display.drawRect(0, 0, 800, 480, GxEPD_BLACK);

    // 좌/우 패널 구분 세로선
    display.drawFastVLine(X_DIV, 0, 480, GxEPD_BLACK);

    // 좌측: 상태어 / 테이블 구분 가로선
    display.drawFastHLine(0, Y_STATUS_END, X_DIV, GxEPD_BLACK);

    // 테이블: 라벨 / 값 구분 세로선
    display.drawFastVLine(X_LABEL_END, Y_STATUS_END, 480 - Y_STATUS_END, GxEPD_BLACK);

    // 테이블: 행 사이 가로선
    display.drawFastHLine(0, Y_ROW2, X_DIV, GxEPD_BLACK);
    display.drawFastHLine(0, Y_ROW3, X_DIV, GxEPD_BLACK);

    // 우측: 이전 / 다음 수업 구분 가로선
    display.drawFastHLine(X_DIV, Y_RIGHT_MID, 800 - X_DIV, GxEPD_BLACK);
}

// ════════════════════════════════════════════════════════════
// 테이블 행 렌더링 (라벨 중앙, 값 중앙)
// ════════════════════════════════════════════════════════════
static void drawTableRow(const char* label, const char* value,
                          int16_t rowY, int16_t rowH) {
    int16_t textY = rowY + (rowH - NG20_H) / 2;

    // 라벨: X_LABEL_END 영역 내 수평 중앙
    if (label && *label) {
        int16_t lw = utf8CharCount(label) * NG20_W;
        int16_t lx = (X_LABEL_END - lw) / 2;
        if (lx < 2) lx = 2;
        ngPrintBold(label, lx, textY, X_LABEL_END - 2);
    }

    // 값: X_LABEL_END ~ X_DIV 영역 내 수평 중앙
    if (value && *value) {
        int16_t vAreaW = X_DIV - X_LABEL_END;
        int16_t vw     = utf8CharCount(value) * NG20_W;
        int16_t vx     = X_LABEL_END + (vAreaW - vw) / 2;
        if (vx < X_LABEL_END + 4) vx = X_LABEL_END + 4;
        ngPrintBold(value, vx, textY, X_DIV - 2);
    }
}

// ════════════════════════════════════════════════════════════
// 우측 패널: 이전/다음 수업 목록 렌더링
// ════════════════════════════════════════════════════════════
static void drawScheduleSection(const char* header, JsonArrayConst items,
                                 int16_t sectionY, int16_t sectionMaxY) {
    int16_t x  = X_DIV + PAD;
    int16_t y  = sectionY + PAD;
    int16_t maxX = 800 - PAD;

    // 헤더 (굵게)
    ngPrintBold(header, x, y, maxX);
    y += NG20_H + 6;

    for (JsonObjectConst item : items) {
        if (y + NG20_H * 2 + 4 > sectionMaxY) break;

        const char* t = item["time"]    | "";
        const char* s = item["subject"] | "";

        // 불릿 (작은 사각형)
        display.fillRect(x, y + NG20_H / 2 - 2, 4, 4, GxEPD_BLACK);

        // 시간 (일반)
        ngPrintLine(display, t, x + 8, y, maxX);
        y += NG20_H + 1;

        // 과목명 (굵게, 들여쓰기)
        ngPrintBold(s, x + 14, y, maxX);
        y += NG20_H + 5;
    }
}

// ════════════════════════════════════════════════════════════
// 메인 렌더링 (JSON 데이터 → 화면)
// ════════════════════════════════════════════════════════════
static void renderClassroomPage(JsonDocument& doc) {
    const char* status    = doc["status"]    | "빈강의실";
    const char* subject   = doc["subject"]   | "";
    const char* professor = doc["professor"] | "";
    const char* time_str  = doc["time"]      | "";
    JsonArrayConst prev   = doc["prev"];
    JsonArrayConst next   = doc["next"];

    // 상태어 색상: 빈강의실만 검정, 나머지 빨강
    uint16_t statusColor = (strcmp(status, "빈강의실") == 0)
                           ? GxEPD_BLACK : GxEPD_RED;

    display.setFullWindow();
    display.firstPage();
    do {
        display.fillScreen(GxEPD_WHITE);

        // ── 선 그리기 ─────────────────────────────────────
        drawLayout();

        // ── 좌측 상단: 상태어 (확대, 수평 중앙) ──────────
        int16_t charH   = NG20_H * STATUS_SCALE;
        int16_t statusY = (Y_STATUS_END - charH) / 2;
        if (statusY < PAD) statusY = PAD;
        ngPrintScaledCentered(status, 0, X_DIV, statusY, STATUS_SCALE, statusColor);

        // ── 좌측 하단: 정보 테이블 3행 ───────────────────
        drawTableRow("과목명",   subject,   Y_STATUS_END, Y_ROW2 - Y_STATUS_END);
        drawTableRow("담당교수", professor, Y_ROW2,       Y_ROW3 - Y_ROW2);
        drawTableRow("강의시간", time_str,  Y_ROW3,       480    - Y_ROW3);

        // ── 우측 상단: 이전 수업 ──────────────────────────
        drawScheduleSection("이전 수업", prev, 0, Y_RIGHT_MID);

        // ── 우측 하단: 다음 수업 ──────────────────────────
        drawScheduleSection("다음 수업", next, Y_RIGHT_MID, 480);

    } while (display.nextPage());

    Serial.println("렌더링 완료");
}

// ════════════════════════════════════════════════════════════
// SPIFFS에서 JSON 로드 후 렌더링
// ════════════════════════════════════════════════════════════
void loadAndRenderPage(int pageNum) {
    String path = "/pages/" + String(pageNum) + ".json";

    if (!SPIFFS.exists(path)) {
        Serial.printf("파일 없음: %s\n", path.c_str());
        return;
    }

    File f = SPIFFS.open(path, "r");
    if (!f) {
        Serial.println("파일 열기 실패");
        return;
    }

    JsonDocument doc;
    DeserializationError err = deserializeJson(doc, f);
    f.close();

    if (err) {
        Serial.printf("JSON 파싱 오류: %s\n", err.c_str());
        return;
    }

    Serial.printf("페이지 %d 렌더링: %s\n", pageNum,
                  doc["status"] | "unknown");
    renderClassroomPage(doc);
}

// ════════════════════════════════════════════════════════════
// setup / loop
// ════════════════════════════════════════════════════════════
void setup() {
    Serial.begin(115200);

    // SPIFFS
    if (!SPIFFS.begin(true)) {
        Serial.println("SPIFFS 마운트 실패");
    } else {
        Serial.println("SPIFFS 마운트 완료");
    }

    // LoRa UART
    Serial2.setRxBufferSize(256);
    Serial2.begin(LORA_BAUD, SERIAL_8N1, LORA_RX, LORA_TX);
    Serial.println("LoRa UART 초기화 완료");

    // e-Paper
    SPI.begin(EPD_SCK, -1, EPD_MOSI, EPD_CS);
    display.init(115200);
    display.setRotation(0);
    Serial.println("e-Paper 초기화 완료");

    // 시작 시 0번 페이지 표시
    loadAndRenderPage(0);
    Serial.println("대기 중 — LoRa 명령 수신 시작...");
}

void loop() {
    if (Serial2.available() >= 2) {
        delay(30);  // 나머지 바이트 도착 대기

        uint8_t buf[4] = {0};
        int len = min((int)Serial2.available(), 3);
        Serial2.readBytes(buf, len);

        uint8_t cmd   = buf[0];
        uint8_t param = buf[1];

        Serial.printf("[LoRa] CMD=0x%02X PARAM=%d (RSSI=-%d)\n",
                      cmd, param, buf[2]);

        switch (cmd) {
            case CMD_SHOW_PAGE:
                currentPage = (int8_t)param;
                loadAndRenderPage(currentPage);
                break;

            case CMD_RELOAD:
                loadAndRenderPage(currentPage);
                break;

            case CMD_STATUS_REQ:
                // TODO: RPi로 현재 페이지 번호 응답 전송
                Serial.printf("상태 요청 → 현재 페이지: %d\n", currentPage);
                break;

            default:
                Serial.printf("알 수 없는 CMD: 0x%02X\n", cmd);
                break;
        }
    }
}
