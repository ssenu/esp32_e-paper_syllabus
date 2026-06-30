// ============================================================
// 2_lora_ping.cpp — 2_lora_ping.py 수신 테스트
// 패킷 구조: [page_num 1B][seq 2B BE][total 2B BE][data]["PING000"][RSSI 1B]
// 사용법: 이 파일을 src/main.cpp로 복사 후 업로드
// ============================================================

#include <Arduino.h>
#include <SPI.h>
#include <GxEPD2_3C.h>
#include <Fonts/FreeSansBold12pt7b.h>

#define EPD_BUSY 25
#define EPD_RST  26
#define EPD_DC   27
#define EPD_CS   15
#define EPD_SCK  13
#define EPD_MOSI 14

#define LORA_RX   16
#define LORA_TX   17
#define LORA_BAUD 9600

GxEPD2_3C<GxEPD2_750c_Z08, GxEPD2_750c_Z08::HEIGHT / 2> display(
    GxEPD2_750c_Z08(EPD_CS, EPD_DC, EPD_RST, EPD_BUSY)
);

void displayText(const char* line1, const char* line2) {
    display.setFullWindow();
    display.firstPage();
    do {
        display.fillScreen(GxEPD_WHITE);
        display.setFont(&FreeSansBold12pt7b);
        display.setTextColor(GxEPD_BLACK);
        display.setTextWrap(true);
        display.setCursor(20, 60);
        display.print(line1);
        display.setCursor(20, 100);
        display.print(line2);
    } while (display.nextPage());
}

void setup() {
    Serial.begin(115200);
    Serial2.setRxBufferSize(512);
    Serial2.begin(LORA_BAUD, SERIAL_8N1, LORA_RX, LORA_TX);
    SPI.begin(EPD_SCK, -1, EPD_MOSI, EPD_CS);
    display.init(115200);
    display.setRotation(0);
    displayText("PING Test Ready", "2_lora_ping.py 실행하세요");
    Serial.println("대기 중 — PING 수신 시작...");
}

void loop() {
    if (Serial2.available() > 0) {
        delay(500);

        uint8_t buf[64] = {0};
        int len = min((int)Serial2.available(), 63);
        len = Serial2.readBytes(buf, len);

        Serial.printf("[RAW] %d bytes: ", len);
        for (int i = 0; i < len; i++) Serial.printf("%02X ", buf[i]);
        Serial.println();

        // 최소 6바이트: 헤더 5B + 데이터 1B 이상 (RSSI 제외)
        if (len < 6) {
            Serial.println("  → 너무 짧음, 무시");
            return;
        }

        uint8_t  rssi     = buf[len - 1];
        uint8_t  page_num = buf[0];
        uint16_t seq      = ((uint16_t)buf[1] << 8) | buf[2];
        uint16_t total    = ((uint16_t)buf[3] << 8) | buf[4];
        int      data_len = len - 1 - 5;  // RSSI 1B + 헤더 5B 제거

        char data[32] = {0};
        if (data_len > 0 && data_len < 32) {
            memcpy(data, buf + 5, data_len);
        }

        Serial.printf("  page=%d  seq=%d/%d  data=\"%s\"  RSSI=-%d dBm\n",
                      page_num, seq, total, data, rssi);

        // e-Paper에 표시
        char line1[32], line2[32];
        snprintf(line1, sizeof(line1), "seq: %d / %d", seq, total);
        snprintf(line2, sizeof(line2), "%s  RSSI:-%ddBm", data, rssi);
        displayText(line1, line2);
    }
}
