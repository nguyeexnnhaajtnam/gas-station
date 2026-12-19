// FAKE I2C — giả lập DS1307 @0x68 (thanh ghi BCD) chạy theo đồng hồ giả: rtc_clock.cpp thật đọc/ghi qua đây.
#pragma once
#include <Arduino.h>

class TwoWire {
 public:
  void begin() {}
  void beginTransmission(uint8_t addr);
  size_t write(uint8_t b);
  uint8_t endTransmission();
  uint8_t requestFrom(uint8_t addr, uint8_t n);
  int read();

 private:
  uint8_t addr_ = 0;
  uint8_t tx_[16] = {0};
  uint8_t txLen_ = 0;
  uint8_t rx_[16] = {0};
  uint8_t rxLen_ = 0, rxPos_ = 0;
};
extern TwoWire Wire;
