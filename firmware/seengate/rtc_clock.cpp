#include "rtc_clock.h"
#include <Wire.h>
#include "board.h"

static uint8_t fromBcd(uint8_t v) { return (v >> 4) * 10 + (v & 0x0F); }
static uint8_t toBcd(uint8_t v) { return ((v / 10) << 4) | (v % 10); }

namespace rtc {

void begin() {
  Wire.begin();
#if defined(WIRE_HAS_TIMEOUT)
  Wire.setWireTimeout(25000, true);   // bus I2C kẹt không được treo cả firmware
#endif
}

bool read(ClockTime& t) {
  Wire.beginTransmission(RTC_I2C_ADDR);
  Wire.write((uint8_t)0);
  if (Wire.endTransmission() != 0) return false;
  if (Wire.requestFrom((uint8_t)RTC_I2C_ADDR, (uint8_t)7) != 7) return false;
  uint8_t r[7];
  for (uint8_t i = 0; i < 7; i++) r[i] = Wire.read();
  if (r[0] & 0x80) return false;                  // CH=1: dao động dừng (mất pin / chưa từng set)
  t.second = fromBcd(r[0] & 0x7F);
  t.minute = fromBcd(r[1] & 0x7F);
  if (r[2] & 0x40) {                              // chế độ 12h
    uint8_t h = fromBcd(r[2] & 0x1F) % 12;
    t.hour = (r[2] & 0x20) ? h + 12 : h;
  } else {
    t.hour = fromBcd(r[2] & 0x3F);
  }
  t.day = fromBcd(r[4] & 0x3F);
  t.month = fromBcd(r[5] & 0x1F);
  t.year = fromBcd(r[6]);
  return sane(t);
}

bool write(const ClockTime& t) {
  if (!sane(t)) return false;
  Wire.beginTransmission(RTC_I2C_ADDR);
  Wire.write((uint8_t)0);
  Wire.write(toBcd(t.second) & 0x7F);             // CH=0 -> chạy
  Wire.write(toBcd(t.minute));
  Wire.write(toBcd(t.hour));                      // 24h
  Wire.write((uint8_t)1);                         // thứ trong tuần: không dùng
  Wire.write(toBcd(t.day));
  Wire.write(toBcd(t.month));
  Wire.write(toBcd(t.year));
  return Wire.endTransmission() == 0;
}

}  // namespace rtc
