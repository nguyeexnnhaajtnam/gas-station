// FAKE IPAddress — chỉ fromString + operator[] (config.cpp).
#pragma once
#include <Arduino.h>

class IPAddress {
 public:
  IPAddress() = default;
  IPAddress(uint8_t a, uint8_t b, uint8_t c, uint8_t d) : b_{a, b, c, d} {}
  bool fromString(const char* s) {
    unsigned v[4];
    char tail;
    if (sscanf(s, "%u.%u.%u.%u%c", &v[0], &v[1], &v[2], &v[3], &tail) != 4) return false;
    for (int i = 0; i < 4; i++) {
      if (v[i] > 255) return false;
      b_[i] = (uint8_t)v[i];
    }
    return true;
  }
  uint8_t operator[](int i) const { return b_[i]; }

 private:
  uint8_t b_[4] = {0, 0, 0, 0};
};
