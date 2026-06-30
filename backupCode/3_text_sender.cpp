// ============================================================
// [LoRa 텍스트 테스트 버전]
// text_sender.py → PC HAT → LoRa → ESP32 HAT → e-Paper 텍스트 표시
// ============================================================

#include <Arduino.h>
#include <SPI.h>
#include <GxEPD2_3C.h>
#include <Fonts/FreeSansBold12pt7b.h>

// ─── e-Paper 핀 (HSPI) ──────────────────────────────────────────────────────
#define EPD_BUSY 25
#define EPD_RST  26
#define EPD_DC   27
#define EPD_CS   15
#define EPD_SCK  13
#define EPD_MOSI 14

// ─── LoRa HAT UART 핀 ────────────────────────────────────────────────────────
#define LORA_RX  16   // ESP32 RX2 ← HAT tx
#define LORA_TX  17   // ESP32 TX2 → HAT rx
// M0, M1 → GND 직결 (항상 전송 모드)

#define LORA_BAUD 9600

// ─── 디스플레이 초기화 ────────────────────────────────────────────────────────
GxEPD2_3C<GxEPD2_750c_Z08, GxEPD2_750c_Z08::HEIGHT / 2> display(
    GxEPD2_750c_Z08(EPD_CS, EPD_DC, EPD_RST, EPD_BUSY)
);

// ─────────────────────────────────────────────────────────────────────────────

void displayText(const char* text) {
    Serial.printf("화면 표시: %s\n", text);
    display.setFullWindow();
    display.firstPage();
    do {
        display.fillScreen(GxEPD_WHITE);
        display.setFont(&FreeSansBold12pt7b);
        display.setTextColor(GxEPD_BLACK);
        display.setTextWrap(true);
        display.setCursor(20, 60);
        display.print(text);
    } while (display.nextPage());
    Serial.println("화면 업데이트 완료");
}

void setup() {
    Serial.begin(115200);

    // ── LoRa UART ──
    Serial2.setRxBufferSize(512);
    Serial2.begin(LORA_BAUD, SERIAL_8N1, LORA_RX, LORA_TX);
    Serial.println("LoRa UART 초기화 완료");

    // ── e-Paper ──
    SPI.begin(EPD_SCK, -1, EPD_MOSI, EPD_CS);
    display.init(115200);
    display.setRotation(0);
    Serial.println("e-Paper 초기화 완료");

    // 시작 메시지
    displayText("LoRa Ready");
    Serial.println("대기 중 — 텍스트 수신 시작...");
}

void loop() {
    if (Serial2.available() > 0) {
        delay(300);  // 데이터 전체 도착 대기

        char buf[256] = {0};
        int avail = min((int)Serial2.available(), 254);
        int len   = Serial2.readBytes((uint8_t*)buf, avail);

        // HAT RSSI 바이트(마지막 1 byte) 및 비출력 문자 제거
        while (len > 0 && (buf[len-1] < 0x20 || buf[len-1] > 0x7E) &&
               (uint8_t)buf[len-1] < 0x80) {
            len--;
        }
        buf[len] = '\0';

        if (len > 0) {
            Serial.printf("수신 (%d bytes): %s\n", len, buf);
            displayText(buf);
        }
    }
}
