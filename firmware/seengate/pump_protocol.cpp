#include "pump_protocol.h"
#include "fw_logic.h"

FrameReader::Feed FrameReader::feed(char c) {
  if (!inFrame_) {
    if (c == '<') { inFrame_ = true; len_ = 0; }
    return Feed::More;
  }
  if (c == '<') { len_ = 0; return Feed::More; }   // khung mới -> bắt đầu lại
  if (c == '>') {
    buf_[len_] = 0;
    inFrame_ = false;
    return Feed::Frame;
  }
  if (len_ >= PUMP_FRAME_MAX) {
    inFrame_ = false;
    buf_[len_] = 0;
    return Feed::Overflow;
  }
  buf_[len_++] = c;
  return Feed::More;
}

uint8_t formatAddr(uint8_t addr, char* out) {
#if PUMP_ADDR_WIDTH == 2
  out[0] = '0' + addr / 10;
  out[1] = '0' + addr % 10;
  return 2;
#else
  if (addr >= 10) { out[0] = '0' + addr / 10; out[1] = '0' + addr % 10; return 2; }
  out[0] = '0' + addr;
  return 1;
#endif
}

static bool parseDigits(const char* p, uint8_t n, uint32_t& out) {
  out = 0;
  for (uint8_t i = 0; i < n; i++) {
    if (p[i] < '0' || p[i] > '9') return false;
    out = out * 10 + (p[i] - '0');
  }
  return true;
}

bool parseTxn(const char* p, uint8_t len, PumpTxn& t) {
  if (len < TXN_MIN_LEN) return false;
  if (!parseDigits(p + TXN_AMOUNT_OFF, TXN_AMOUNT_LEN, t.amount)) return false;
  if (!parseDigits(p + TXN_VOLUME_OFF, TXN_VOLUME_LEN, t.volumeRaw)) return false;
  char d = p[TXN_DOT_OFF];
  if (d < '0' || d > '4') return false;
  t.decimals = d - '0';
  memcpy(t.status, p + TXN_STATUS_OFF, TXN_STATUS_LEN);
  t.status[TXN_STATUS_LEN] = 0;
  t.done = strcmp(t.status, TXN_STATUS_DONE) == 0;
  memcpy(t.time, p + TXN_TIME_OFF, TXN_TIME_LEN);
  t.time[TXN_TIME_LEN] = 0;
  uint32_t h = fnv1a(p + TXN_AMOUNT_OFF, TXN_AMOUNT_LEN);
  h = fnv1a(p + TXN_VOLUME_OFF, TXN_VOLUME_LEN, h);
  h = fnv1a(p + TXN_DOT_OFF, 1, h);
  t.fp = fnv1a(p + TXN_TIME_OFF, TXN_TIME_LEN, h);
  return true;
}

bool parsePrice(const char* p, uint8_t len, uint32_t& price) {
  if (len < PRICE_OFF + PRICE_LEN) return false;
  return parseDigits(p + PRICE_OFF, PRICE_LEN, price) && price > 0;
}

bool parseTotalizer(const char* p, uint8_t len, uint32_t& total) {
  return len >= TOTAL_OFF + TOTAL_LEN && parseDigits(p + TOTAL_OFF, TOTAL_LEN, total);
}

bool parseCounter(const char* p, uint8_t len, uint32_t& count) {
  return len >= COUNT_OFF + COUNT_LEN && parseDigits(p + COUNT_OFF, COUNT_LEN, count);
}

void formatScaled(uint32_t raw, uint8_t decimals, char* out, size_t len) {
  uint32_t div = 1;
  for (uint8_t i = 0; i < decimals; i++) div *= 10;
  if (decimals == 0) { snprintf_P(out, len, PSTR("%lu"), (unsigned long)raw); return; }
  char frac[6];
  uint32_t f = raw % div;
  for (int8_t i = decimals - 1; i >= 0; i--) { frac[i] = '0' + f % 10; f /= 10; }
  frac[decimals] = 0;
  snprintf_P(out, len, PSTR("%lu.%s"), (unsigned long)(raw / div), frac);
}
