#include "identity.h"
#include <stdio.h>

void makeIdentifier(char building, uint16_t room, bool configured, uint8_t unit,
                    const uint8_t mac[6], char* out, size_t outSize) {
    if (configured) {
        if (unit > 1) snprintf(out, outSize, "%c%u-%u", building, (unsigned)room, (unsigned)unit);
        else          snprintf(out, outSize, "%c%u", building, (unsigned)room);
    } else {
        snprintf(out, outSize, "NEW-%02X%02X", mac[4], mac[5]);
    }
}
