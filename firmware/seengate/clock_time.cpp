#include "clock_time.h"

static const uint8_t DAYS_IN_MONTH[] PROGMEM = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};

static uint8_t daysIn(uint8_t year, uint8_t month) {
  uint8_t d = pgm_read_byte(DAYS_IN_MONTH + month - 1);
  return (month == 2 && year % 4 == 0) ? d + 1 : d;
}

namespace rtc {

bool sane(const ClockTime& t) {
  return t.year >= 24 && t.year <= 99 && t.month >= 1 && t.month <= 12 && t.day >= 1
      && t.day <= daysIn(t.year, t.month) && t.hour < 24 && t.minute < 60 && t.second < 60;
}

bool parse(const char* s, ClockTime& t) {
  uint16_t v[6] = {0};
  uint8_t idx = 0;
  bool inNum = false;
  for (; *s && idx < 6; s++) {
    if (*s >= '0' && *s <= '9') { v[idx] = v[idx] * 10 + (*s - '0'); inNum = true; }
    else if (inNum) { idx++; inNum = false; }
  }
  if (inNum) idx++;
  if (idx != 6 || v[0] < 2000 || v[0] > 2099) return false;
  for (uint8_t i = 1; i < 6; i++) if (v[i] > 99) return false;   // không cắt 257 -> 1 (tháng 1) rồi lọt sane()
  t.year = (uint8_t)(v[0] - 2000); t.month = (uint8_t)v[1]; t.day = (uint8_t)v[2];
  t.hour = (uint8_t)v[3]; t.minute = (uint8_t)v[4]; t.second = (uint8_t)v[5];
  return sane(t);
}

uint32_t secondsSince2000(const ClockTime& t) {
  uint32_t days = 0;
  for (uint8_t y = 0; y < t.year; y++) days += (y % 4 == 0) ? 366 : 365;
  for (uint8_t m = 1; m < t.month; m++) days += daysIn(t.year, m);
  days += t.day - 1;
  return ((days * 24UL + t.hour) * 60UL + t.minute) * 60UL + t.second;
}

void fromSecondsSince2000(uint32_t s, ClockTime& t) {
  t.second = s % 60; s /= 60;
  t.minute = s % 60; s /= 60;
  t.hour = s % 24;
  uint32_t days = s / 24;
  uint8_t y = 0;
  while (y < 99 && days >= (uint32_t)((y % 4 == 0) ? 366 : 365)) { days -= (y % 4 == 0) ? 366 : 365; y++; }
  uint8_t m = 1;
  while (m < 12 && days >= daysIn(y, m)) { days -= daysIn(y, m); m++; }
  t.year = y; t.month = m; t.day = (uint8_t)days + 1;
}

void formatIso(const ClockTime& t, char* out, size_t len) {
  snprintf_P(out, len, PSTR("20%02u-%02u-%02uT%02u:%02u:%02u" TZ_SUFFIX),
             t.year, t.month, t.day, t.hour, t.minute, t.second);
}

}  // namespace rtc
