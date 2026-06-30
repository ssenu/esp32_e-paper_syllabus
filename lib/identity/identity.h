#pragma once
#include <stdint.h>
#include <stddef.h>

// 식별자 문자열을 out에 기록.
//  configured=true  → unit<=1: "<building><room>"  예) "E803"
//                     unit>1 : "<building><room>-<unit>"  예) "E803-2" (뒷문)
//  configured=false → "NEW-XXXX"           (mac[4],mac[5] 대문자 hex)
// mac 은 항상 6바이트 유효 배열이어야 한다(configured=true 면 사용되지 않으나 유효해야 함).
void makeIdentifier(char building, uint16_t room, bool configured, uint8_t unit,
                    const uint8_t mac[6], char* out, size_t outSize);
