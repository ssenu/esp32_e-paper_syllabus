// ============================================================
// LoRa 29바이트 패킷 전송 속도(연속성) 측정 테스트
//
//   29바이트 패킷을 N개 버스트로 연속 전송하면서 간격을 줄여가며,
//   몇 개나 유실 없이 도착하는지 측정.
//
//   프레임 규칙 (29바이트, 송신 8_rate_test.py와 일치):
//     [0]    = 0xAA  마커
//     [1]    = seq    (0..N-1)
//     [2]    = burst  (버스트 id, 간격별로 증가)
//     [3]    = N      (이 버스트의 총 패킷 수)
//     [4..28]= 채움(0)
//
//   버스트 경계: 600ms 이상 idle 이면 한 버스트 종료로 간주.
//   복구: backupCode/main.cpp 를 src/ 로 복사.
// ============================================================

#include <Arduino.h>

#define LORA_RX   16
#define LORA_TX   17
#define LORA_BAUD 9600
#define FRAME     29
#define IDLE_MS   600

static uint8_t buf[4096];

void setup() {
    Serial.begin(115200);
    delay(300);
    Serial2.setRxBufferSize(4096);
    Serial2.begin(LORA_BAUD, SERIAL_8N1, LORA_RX, LORA_TX);
    Serial.println();
    Serial.println("=== LoRa 29B 전송속도 테스트 ===");
    Serial.println("8_rate_test.py 실행. 버스트별 유실 개수를 확인하세요.");
    Serial.println();
}

void loop() {
    if (Serial2.available() <= 0) return;

    // 한 버스트를 idle 윈도우로 모두 누적 + 수신 소요시간 측정
    int len = 0;
    unsigned long start = millis();   // 첫 바이트 도착 시각
    unsigned long last  = start;
    while (millis() - last < IDLE_MS) {
        while (Serial2.available() > 0 && len < (int)sizeof(buf)) {
            buf[len++] = (uint8_t)Serial2.read();
            last = millis();
        }
    }
    unsigned long span = last - start;            // 첫~끝 바이트 수신 구간(ms)
    float bps = span > 0 ? (len * 1000.0f / span) : 0;

    // 29B 프레임 단위로 파싱
    bool seen[256] = {false};
    int  burst = -1, total = -1, valid = 0, bad = 0;
    for (int i = 0; i + FRAME <= len; i += FRAME) {
        if (buf[i] != 0xAA) { bad++; continue; }   // 마커 어긋남 = 정렬 깨짐
        int seq = buf[i + 1];
        burst   = buf[i + 2];
        total   = buf[i + 3];
        if (!seen[seq]) { seen[seq] = true; valid++; }
    }

    int frames = len / FRAME;
    int rem    = len % FRAME;
    Serial.printf("[BURST id=%d N=%d] bytes=%d frames=%d valid=%d bad=%d rem=%d  span=%lums  %.0fB/s\n",
                  burst, total, len, frames, valid, bad, rem, span, bps);

    // 0..N-1 중 빠진 seq
    if (total > 0) {
        Serial.print("  missing:");
        int miss = 0;
        for (int s = 0; s < total; s++)
            if (!seen[s]) { Serial.printf(" %d", s); miss++; }
        Serial.printf("%s  (loss=%d/%d)\n", miss ? "" : " none", miss, total);
    }
}
