#pragma once
#include <stdint.h>
#include <string.h>
#define ESP_MAC_BT 2
inline int esp_read_mac(uint8_t* mac, int) { memcpy(mac, "\xDE\xAD\xBE\xEF\x00\x01", 6); return 0; }
