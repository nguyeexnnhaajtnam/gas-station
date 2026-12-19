// Phần TÍNH TOÁN thời gian (không đụng I2C) — test được trên máy tính. Đọc/ghi chip RTC ở rtc_clock.*.
#pragma once
#include "pgm_compat.h"

#define TZ_SUFFIX "+07:00"   // RTC giữ giờ Việt Nam

struct ClockTime { uint8_t year, month, day, hour, minute, second; };  // year = 0..99 (20xx), giờ Việt Nam

namespace rtc {
  bool sane(const ClockTime& t);           // năm 2024..2099 và ngày/giờ hợp lệ
  bool parse(const char* s, ClockTime& t); // "YYYY-MM-DD HH:MM:SS"
  uint32_t secondsSince2000(const ClockTime& t);
  void fromSecondsSince2000(uint32_t s, ClockTime& t);   // ngược của secondsSince2000
  void formatIso(const ClockTime& t, char* out, size_t len);  // 2026-12-04T20:30:00+07:00
}
