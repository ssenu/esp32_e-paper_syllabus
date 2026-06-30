// ============================================================
// [마크다운 LoRa 수신 + e-Paper 렌더링 버전]
// rendering.py → PC HAT → LoRa → ESP32 HAT → e-Paper
// ============================================================

#include <Arduino.h>
#include <SPI.h>
#include <GxEPD2_3C.h>
#include "fonts/KoreanFont.h"   // NanumGothic16 + 렌더러

// ─── e-Paper 핀 (HSPI) ──────────────────────────────────────────────────────
#define EPD_BUSY 25
#define EPD_RST  26
#define EPD_DC   27
#define EPD_CS   15
#define EPD_SCK  13
#define EPD_MOSI 14

// ─── LoRa HAT UART ───────────────────────────────────────────────────────────
#define LORA_RX   16
#define LORA_TX   17
#define LORA_BAUD 9600

// ─── 패킷 재조립 설정 ────────────────────────────────────────────────────────
#define MAX_PKTS    512
#define MAX_TEXT    10240   // 10KB — 20B × 512패킷 충분

// ─── 화면 레이아웃 ───────────────────────────────────────────────────────────
#define MARGIN_X    8
#define MARGIN_Y    8
#define LINE_BODY   (NG16_H + 4)   // 일반 텍스트 줄 높이
#define LINE_TABLE  (NG16_H + 3)   // 테이블 행 높이
#define DISP_W      800
#define DISP_H      480
// ────────────────────────────────────────────────────────────────────────────

GxEPD2_3C<GxEPD2_750c_Z08, GxEPD2_750c_Z08::HEIGHT / 2> display(
    GxEPD2_750c_Z08(EPD_CS, EPD_DC, EPD_RST, EPD_BUSY)
);

// ─── 재조립 버퍼 ─────────────────────────────────────────────────────────────
static char     mdBuf[MAX_TEXT + 1];
static uint32_t mdLen       = 0;   // 누적 텍스트 길이
static uint16_t pktTotal    = 0;
static uint16_t pktCount    = 0;
static uint8_t  currentPage = 0xFF;

// ─── 마크다운 렌더러 ──────────────────────────────────────────────────────────

// 테이블 행 1줄 렌더링 (|셀|셀|셀| 형식)
static void renderTableRow(const char* line, int16_t y) {
    // 컬럼 수 계산
    int numCols = 0;
    for (const char* p = line; *p && *p != '\n'; p++)
        if (*p == '|') numCols++;
    if (numCols < 2) return;
    numCols--;  // 마지막 | 제외

    int16_t x0   = MARGIN_X;
    int16_t x1   = DISP_W - MARGIN_X;
    int16_t colW = (x1 - x0) / numCols;

    // 상단/하단 테두리
    display.drawFastHLine(x0, y,                   x1 - x0, GxEPD_BLACK);
    display.drawFastHLine(x0, y + LINE_TABLE - 1,  x1 - x0, GxEPD_BLACK);

    // 셀 렌더링
    const char* p = line + 1;  // 첫 '|' 건너뜀
    for (int col = 0; col < numCols; col++) {
        int16_t cx = x0 + col * colW;

        // 좌측 세로선
        display.drawFastVLine(cx, y, LINE_TABLE, GxEPD_BLACK);

        // 셀 내용 추출
        const char* cs = p;
        while (*p && *p != '|' && *p != '\n') p++;

        static char cell[64];
        int len = min((int)(p - cs), 62);
        // 앞뒤 공백 제거
        while (len > 0 && *cs == ' ') { cs++; len--; }
        while (len > 0 && cs[len - 1] == ' ') len--;
        memcpy(cell, cs, len);
        cell[len] = '\0';

        // 셀 텍스트 출력 (컬럼 너비 초과 시 잘라냄)
        ngPrintLine(display, cell, cx + 3, y + 1, cx + colW - 2);

        if (*p == '|') p++;
    }
    // 우측 세로선
    display.drawFastVLine(x0 + numCols * colW, y, LINE_TABLE, GxEPD_BLACK);
}

// 마크다운 텍스트를 화면에 그리기 (firstPage/nextPage 루프 안에서 호출)
static void renderContent() {
    int16_t     y   = MARGIN_Y;
    const char* p   = mdBuf;

    while (*p && y < DISP_H - NG16_H) {
        // 줄 끝 탐색
        const char* le = p;
        while (*le && *le != '\n') le++;
        int lineLen = (int)(le - p);

        if (lineLen == 0) {
            // 빈 줄
            y += 8;

        } else if (p[0] == '#' && p[1] == '#') {
            // ## 소제목
            static char buf[256];
            int l = min(lineLen - 2, 254);
            memcpy(buf, p + 2, l); buf[l] = '\0';
            ngPrint(display, buf, MARGIN_X, y, DISP_W - MARGIN_X);
            y += LINE_BODY + 2;

        } else if (p[0] == '#') {
            // # 대제목 (1px 오프셋 중첩으로 굵기 효과)
            static char buf[256];
            int l = min(lineLen - 1, 254);
            memcpy(buf, p + 1, l); buf[l] = '\0';
            ngPrint(display, buf, MARGIN_X,     y, DISP_W - MARGIN_X);
            ngPrint(display, buf, MARGIN_X + 1, y, DISP_W - MARGIN_X);
            y += LINE_BODY + 6;

        } else if (lineLen >= 3 && p[0] == '-' && p[1] == '-' && p[2] == '-') {
            // --- 구분선
            display.drawFastHLine(MARGIN_X, y + 6, DISP_W - MARGIN_X * 2, GxEPD_BLACK);
            y += 14;

        } else if (p[0] == '|') {
            // 테이블 행
            static char buf[256];
            int l = min(lineLen, 254);
            memcpy(buf, p, l); buf[l] = '\0';
            renderTableRow(buf, y);
            y += LINE_TABLE;

        } else {
            // 일반 텍스트
            static char buf[256];
            int l = min(lineLen, 254);
            memcpy(buf, p, l); buf[l] = '\0';
            ngPrint(display, buf, MARGIN_X, y, DISP_W - MARGIN_X);
            y += LINE_BODY;
        }

        p = (*le == '\n') ? le + 1 : le;
    }
}

void renderMarkdown() {
    Serial.println("e-Paper 렌더링 시작...");
    display.setFullWindow();
    display.firstPage();
    do {
        display.fillScreen(GxEPD_WHITE);
        renderContent();
    } while (display.nextPage());
    Serial.println("렌더링 완료");
}

// ─── 패킷 수신 처리 ──────────────────────────────────────────────────────────
void processPacket(uint8_t* buf, int len) {
    // [PAGE 1B][SEQ 2B BE][TOTAL 2B BE][DLEN 1B][DATA...][RSSI 1B]
    if (len < 7) return;

    uint8_t  page  = buf[0];
    uint16_t seq   = ((uint16_t)buf[1] << 8) | buf[2];
    uint16_t total = ((uint16_t)buf[3] << 8) | buf[4];
    uint8_t  dlen  = buf[5];   // 송신쪽이 명시한 정확한 데이터 길이
    uint8_t* data  = buf + 6;  // 헤더 6B 이후가 데이터

    // RSSI 등 HAT 여분 바이트는 무시, dlen만 신뢰
    if (dlen == 0 || (int)(6 + dlen) > len) return;

    if (dlen <= 0 || total == 0 || total > MAX_PKTS) return;

    // 새 페이지 수신 시작
    if (page != currentPage || total != pktTotal) {
        memset(mdBuf, 0, sizeof(mdBuf));
        mdLen       = 0;
        pktTotal    = total;
        pktCount    = 0;
        currentPage = page;
        Serial.printf("새 페이지 %d 수신 시작 (총 %d 패킷)\n", page + 1, total);
    }

    // 순서대로만 수락 (in-order)
    if (seq != pktCount) {
        Serial.printf("  순서 불일치: 기대 %d, 수신 %d → 무시\n", pktCount, seq);
        return;
    }

    // 순서대로 이어붙이기 (CHUNK_SIZE 동기화 불필요)
    if (mdLen + dlen > MAX_TEXT) dlen = MAX_TEXT - mdLen;
    if (dlen <= 0) return;

    memcpy(mdBuf + mdLen, data, dlen);
    mdLen += dlen;
    pktCount++;

    Serial.printf("  패킷 %d/%d (%d bytes, RSSI:-%d, 누적 %d bytes)\n",
                  seq + 1, total, dlen, buf[len - 1], mdLen);

    // 전체 수신 완료
    if (pktCount >= total) {
        mdBuf[mdLen] = '\0';
        Serial.printf("수신 완료 (총 %d bytes) → 렌더링 시작\n", mdLen);
        renderMarkdown();
    }
}

// ─── setup / loop ────────────────────────────────────────────────────────────
void setup() {
    Serial.begin(115200);

    Serial2.setRxBufferSize(512);
    Serial2.begin(LORA_BAUD, SERIAL_8N1, LORA_RX, LORA_TX);
    Serial.println("LoRa UART 초기화 완료");

    SPI.begin(EPD_SCK, -1, EPD_MOSI, EPD_CS);
    display.init(115200);
    display.setRotation(0);
    Serial.println("e-Paper 초기화 완료");

    // 시작 화면
    display.setFullWindow();
    display.firstPage();
    do {
        display.fillScreen(GxEPD_WHITE);
        ngPrint(display, "LoRa Ready", MARGIN_X, MARGIN_Y + 20);
        ngPrint(display, "rendering.py 를 실행하세요", MARGIN_X, MARGIN_Y + 44);
    } while (display.nextPage());

    Serial.println("대기 중 — LoRa 패킷 수신 시작...");
}

void loop() {
    if (Serial2.available() > 0) {
        delay(500);  // 패킷 전체 도착 대기

        static uint8_t buf[512];
        int len = min((int)Serial2.available(), 511);
        len = Serial2.readBytes(buf, len);

        Serial.printf("[수신] %d bytes\n", len);
        processPacket(buf, len);
    }
}
