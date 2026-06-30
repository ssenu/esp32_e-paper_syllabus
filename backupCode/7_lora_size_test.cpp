// ============================================================
// LoRa 패킷 최대 수신 크기 측정 테스트
//
//   한 번에 보낸 바이트가 ESP32까지 몇 개나 온전히 도착하는지 측정.
//   200ms idle 윈도우로 누적 수신 → HAT이 내부 분할해 보내도 합산.
//
//   페이로드 규칙 (송신 스크립트 7_size_test.py와 일치):
//     buf[0]      = 의도한 페이로드 크기 N
//     buf[1..N-1] = 1,2,3,... (mod 256) 카운터
//   => 받은 개수(got)와 buf[0](sent)을 비교해 잘림/유실 판별.
//
//   백업된 운영 펌웨어로 되돌리려면 backupCode/main.cpp 를 src/ 로 복사.
// ============================================================

#include <Arduino.h>

#define LORA_RX   16
#define LORA_TX   17
#define LORA_BAUD 9600

static uint8_t buf[512];

void setup() {
    Serial.begin(115200);
    delay(300);

    // UART 하드웨어 RX 버퍼를 넉넉히 (기본 256 → 2048)
    Serial2.setRxBufferSize(2048);
    Serial2.begin(LORA_BAUD, SERIAL_8N1, LORA_RX, LORA_TX);

    Serial.println();
    Serial.println("=== LoRa 패킷 크기 측정 테스트 ===");
    Serial.println("송신 스크립트(7_size_test.py)를 실행하세요.");
    Serial.println("got = 실제 도착 바이트 수 / sent = 송신측이 의도한 크기");
    Serial.println();
}

void loop() {
    if (Serial2.available() <= 0) return;

    // 첫 바이트 도착 후, 200ms 동안 새 바이트가 없을 때까지 계속 읽어 누적
    int len = 0;
    unsigned long lastByte = millis();
    while (millis() - lastByte < 200) {
        while (Serial2.available() > 0 && len < (int)sizeof(buf)) {
            buf[len++] = (uint8_t)Serial2.read();
            lastByte = millis();
        }
    }

    int sent  = (len > 0) ? buf[0]        : -1;
    int first = (len > 1) ? buf[1]        : -1;
    int last  = (len > 0) ? buf[len - 1]  : -1;

    bool ok = (sent == len);   // 받은 개수가 buf[0]이 말한 크기와 같으면 온전
    Serial.printf("[RX] got=%3d  sent=%3d  first=%3d  last=%3d  %s\n",
                  len, sent, first, last, ok ? "OK" : "<<< MISMATCH");

    // 앞부분 일부 hex 덤프 (최대 32바이트)
    Serial.print("     hex: ");
    int dump = len < 32 ? len : 32;
    for (int i = 0; i < dump; i++) Serial.printf("%02X ", buf[i]);
    if (len > dump) Serial.print("...");
    Serial.println();
}
