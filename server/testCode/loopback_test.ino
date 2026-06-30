// Serial2 루프백 테스트
// GPIO17(TX) ←점퍼→ GPIO16(RX) 연결 후 업로드
// 시리얼 모니터에서 "OK: 48 45 4C 4C 4F" 보이면 Serial2 정상

void setup() {
    Serial.begin(115200);
    Serial2.begin(9600, SERIAL_8N1, 16, 17);
    Serial.println("루프백 테스트 시작 (TX17-RX16 연결됐는지 확인)");
}

void loop() {
    Serial2.write("HELLO");
    delay(500);

    if (Serial2.available() > 0) {
        Serial.print("OK: ");
        while (Serial2.available())
            Serial.printf("%02X ", Serial2.read());
        Serial.println();
    } else {
        Serial.println("수신 없음 — TX/RX 점퍼 확인 또는 핀 충돌");
    }
    delay(1000);
}
