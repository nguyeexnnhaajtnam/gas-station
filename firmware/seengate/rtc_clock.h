// RTC trên board = DS1307 (U9, pin cúc 3V, thạch anh 32.768k Z3) — [Verified sơ đồ Mach_Master 2026-12-15].
// I2C ở SCL D21/SDA D20 nghiêng về DS1307 -> module này viết cho DS1307 (không cần thư viện ngoài).
// Phần tính toán thời gian (parse, secondsSince2000, formatIso) ở clock_time.h.
#pragma once
#include <Arduino.h>
#include "clock_time.h"

namespace rtc {
  void begin();
  bool read(ClockTime& t);                 // false nếu không có chip, đồng hồ dừng (CH=1) hoặc giá trị vô lý
  bool write(const ClockTime& t);
}
