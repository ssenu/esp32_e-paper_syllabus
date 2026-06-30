// ============================================================
// LoRa M0/M1 모드 레벨 확정 테스트
//
//   M0(GPIO32)/M1(GPIO33)을 4가지 조합으로 걸어보고,
//   각 조합에서 설정 읽기 명령(0xC1 00 09)에 정상 응답(0xC1...)이
//   오는 조합 = "설정 모드"를 하드웨어로 확정한다.
//
//   배선: LoRa TXD->16, RXD->17, M0->32, M1->33, VCC->3V3, GND->GND
//   복구: backupCode/main.cpp 를 src/ 로 복사.
// ============================================================

#include <Arduino.h>

#define LORA_RX   16
#define LORA_TX   17
#define LORA_BAUD 9600
#define PIN_M0    32
#define PIN_M1    33

// 설정 읽기 명령 (config_hat.py 의 read_config 와 동일): 레지스터 0x00 부터 9개
static const uint8_t READ_CMD[3] = { 0xC1, 0x00, 0x09 };

static void setMode(int m1, int m0) {
    digitalWrite(PIN_M1, m1 ? HIGH : LOW);
    digitalWrite(PIN_M0, m0 ? HIGH : LOW);
    delay(150);  // 모드 전환 안정화
}

static void printHex(const uint8_t* b, int n) {
    for (int i = 0; i < n; i++) Serial.printf("%02X ", b[i]);
}

// 한 조합에서 설정 읽기 시도. 정상 응답이면 true.
static bool tryMode(int m1, int m0) {
    setMode(m1, m0);

    // RX 비우기
    while (Serial2.available() > 0) Serial2.read();

    Serial2.write(READ_CMD, sizeof(READ_CMD));
    Serial2.flush();
    delay(300);

    uint8_t buf[64];
    int len = 0;
    while (Serial2.available() > 0 && len < (int)sizeof(buf))
        buf[len++] = (uint8_t)Serial2.read();

    Serial.printf("[M1=%d M0=%d] resp=%d bytes: ", m1, m0, len);
    printHex(buf, len);

    bool ok = (len >= 12 && buf[0] == 0xC1);
    if (ok) {
        // config_hat.py 의 parse_config 와 동일하게 해석
        int addr  = (buf[3] << 8) | buf[4];
        int netid = buf[5];
        int freq  = buf[8] + 850;             // 868M 모델: START_FREQ=850
        Serial.printf("  <== 설정 모드! addr=%d net=%d freq=%dMHz", addr, netid, freq);
    }
    Serial.println();
    return ok;
}

void setup() {
    Serial.begin(115200);
    delay(400);
    pinMode(PIN_M0, OUTPUT);
    pinMode(PIN_M1, OUTPUT);
    Serial2.begin(LORA_BAUD, SERIAL_8N1, LORA_RX, LORA_TX);
    delay(200);

    Serial.println();
    Serial.println("=== LoRa M0/M1 모드 확정 테스트 ===");
    Serial.println("M0->GPIO32, M1->GPIO33. 0xC1 응답이 오는 조합이 설정 모드.");
    Serial.println();

    int foundM1 = -1, foundM0 = -1;
    const int combos[4][2] = { {0,0}, {0,1}, {1,0}, {1,1} };  // {M1, M0}
    for (int i = 0; i < 4; i++) {
        if (tryMode(combos[i][0], combos[i][1])) {
            foundM1 = combos[i][0];
            foundM0 = combos[i][1];
        }
        delay(200);
    }

    Serial.println();
    if (foundM1 >= 0)
        Serial.printf(">>> 결론: 설정 모드 = M1=%d, M0=%d / 전송 모드 = M1=0, M0=0\n",
                      foundM1, foundM0);
    else
        Serial.println(">>> 어떤 조합도 응답 없음 — 배선(16/17/32/33)·전원·GND 확인 필요");

    // 전송(운영) 모드로 복귀
    setMode(0, 0);
    Serial.println(">>> 전송 모드(M1=0,M0=0)로 복귀. 끝.");
}

void loop() {
    // 1회성 테스트: setup 에서 끝. 유휴.
    delay(1000);
}
