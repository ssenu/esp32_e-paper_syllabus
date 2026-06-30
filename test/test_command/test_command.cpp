#include <unity.h>
#include "command.h"

void setUp() {}
void tearDown() {}

// 정상: 'E', 803 (0x0323)
void test_valid() {
    uint8_t buf[4] = {0x01, 'E', 0x03, 0x23};
    SetRoom sr;
    TEST_ASSERT_EQUAL_INT(CMD_OK, parseSetRoom(buf, 4, &sr));
    TEST_ASSERT_EQUAL_CHAR('E', sr.building);
    TEST_ASSERT_EQUAL_UINT16(803, sr.room);
}

// 잘못된 building 'Z'
void test_bad_building() {
    uint8_t buf[4] = {0x01, 'Z', 0x03, 0x23};
    SetRoom sr;
    TEST_ASSERT_EQUAL_INT(CMD_ERR_BUILDING, parseSetRoom(buf, 4, &sr));
}

// room 0 (범위 밖)
void test_bad_room_zero() {
    uint8_t buf[4] = {0x01, 'E', 0x00, 0x00};
    SetRoom sr;
    TEST_ASSERT_EQUAL_INT(CMD_ERR_ROOM, parseSetRoom(buf, 4, &sr));
}

// 길이 부족
void test_bad_length() {
    uint8_t buf[2] = {0x01, 'E'};
    SetRoom sr;
    TEST_ASSERT_EQUAL_INT(CMD_ERR_FORMAT, parseSetRoom(buf, 2, &sr));
}

// 알 수 없는 CMD
void test_unknown_cmd() {
    uint8_t buf[4] = {0x09, 'E', 0x03, 0x23};
    SetRoom sr;
    TEST_ASSERT_EQUAL_INT(CMD_ERR_FORMAT, parseSetRoom(buf, 4, &sr));
}

// 상한 경계: 9999 허용 (0x270F)
void test_room_max_valid() {
    uint8_t buf[4] = {0x01, 'E', 0x27, 0x0F};
    SetRoom sr;
    TEST_ASSERT_EQUAL_INT(CMD_OK, parseSetRoom(buf, 4, &sr));
    TEST_ASSERT_EQUAL_UINT16(9999, sr.room);
}

// 상한 초과: 10000 거부 (0x2710)
void test_room_over_max() {
    uint8_t buf[4] = {0x01, 'E', 0x27, 0x10};
    SetRoom sr;
    TEST_ASSERT_EQUAL_INT(CMD_ERR_ROOM, parseSetRoom(buf, 4, &sr));
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_valid);
    RUN_TEST(test_bad_building);
    RUN_TEST(test_bad_room_zero);
    RUN_TEST(test_bad_length);
    RUN_TEST(test_unknown_cmd);
    RUN_TEST(test_room_max_valid);
    RUN_TEST(test_room_over_max);
    return UNITY_END();
}
