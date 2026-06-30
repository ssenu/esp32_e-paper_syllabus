#include <unity.h>
#include "identity.h"
#include <string.h>

void setUp() {}
void tearDown() {}

// 설정완료(단일/앞문 unit=1): "E803"
void test_configured_format() {
    char out[18];
    uint8_t mac[6] = {0x00,0x11,0x22,0x33,0x3C,0x7A};
    makeIdentifier('E', 803, true, 1, mac, out, sizeof(out));
    TEST_ASSERT_EQUAL_STRING("E803", out);
}

// 뒷문(unit=2): "E803-2"
void test_configured_unit2() {
    char out[18];
    uint8_t mac[6] = {0,0,0,0,0,0};
    makeIdentifier('E', 803, true, 2, mac, out, sizeof(out));
    TEST_ASSERT_EQUAL_STRING("E803-2", out);
}

// 미설정: "NEW-" + MAC 하위 2바이트 (대문자 hex)
void test_unconfigured_format() {
    char out[18];
    uint8_t mac[6] = {0xAA,0xBB,0xCC,0xDD,0x3C,0x7A};
    makeIdentifier('E', 0, false, 1, mac, out, sizeof(out));
    TEST_ASSERT_EQUAL_STRING("NEW-3C7A", out);
}

// 다른 건물/호수
void test_configured_other() {
    char out[18];
    uint8_t mac[6] = {0,0,0,0,0,0};
    makeIdentifier('M', 101, true, 1, mac, out, sizeof(out));
    TEST_ASSERT_EQUAL_STRING("M101", out);
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_configured_format);
    RUN_TEST(test_configured_unit2);
    RUN_TEST(test_unconfigured_format);
    RUN_TEST(test_configured_other);
    return UNITY_END();
}
