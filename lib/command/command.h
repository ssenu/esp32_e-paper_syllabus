#pragma once
#include <stdint.h>

#define CMD_SET_ROOM 0x01

typedef enum {
    CMD_OK           = 0,
    CMD_ERR_BUILDING = 1,   // Info lastErr=1
    CMD_ERR_ROOM     = 2,   // Info lastErr=2
    CMD_ERR_FORMAT   = 3    // 길이/CMD 오류 → 응답 안 함
} CmdResult;

typedef struct {
    char     building;
    uint16_t room;
    uint8_t  unit;       // 앞문=1 / 뒷문=2 (없으면 1)
} SetRoom;

// buf=[CMD][building][room_H][room_L]([unit]). SET_ROOM만 처리. unit 생략 시 1.
CmdResult parseSetRoom(const uint8_t* buf, int len, SetRoom* out);
