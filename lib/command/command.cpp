#include "command.h"

CmdResult parseSetRoom(const uint8_t* buf, int len, SetRoom* out) {
    if (!out || len < 4 || buf[0] != CMD_SET_ROOM) return CMD_ERR_FORMAT;
    char b = (char)buf[1];
    if (b != 'E' && b != 'A' && b != 'S' && b != 'M') return CMD_ERR_BUILDING;
    uint16_t r = ((uint16_t)buf[2] << 8) | buf[3];
    if (r < 1 || r > 9999) return CMD_ERR_ROOM;
    out->building = b;
    out->room = r;
    out->unit = (len >= 5 && buf[4] >= 1) ? buf[4] : 1;   // unit 생략/0 → 1
    return CMD_OK;
}
