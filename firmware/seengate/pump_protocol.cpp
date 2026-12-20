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

// tien/lit: 8 ký tự, hàng đơn vị đứng TRƯỚC (little-endian); ':' = vị trí trống (không có chữ số ở đó, KHÔNG
// phải "chữ số 0"). Bất kỳ ký tự nào khác '0'-'9'/':' (vd ';' khi trụ xoá giao dịch giữa chừng, §14 mục 5c/5e)
// -> khung không có số hợp lệ, trả về false để parseTxn bỏ qua cả lần đọc (không suy ra số từ khung đó).
static bool decode8(const char* p, uint32_t& out) {
  out = 0;
  uint32_t scale = 1;
  for (uint8_t i = 0; i < 8; i++) {
    char c = p[i];
    if (c == ':') { /* vị trí trống: không cộng gì, vẫn hợp lệ */ }
    else if (c >= '0' && c <= '9') out += (uint32_t)(c - '0') * scale;
    else return false;
    scale *= 10;
  }
  return true;
}

bool parseTxn(const char* p, uint8_t len, PumpTxn& t) {
  if (len < TXN_MIN_LEN) return false;
  if (!decode8(p + TXN_AMOUNT_OFF, t.amount)) return false;
  if (!decode8(p + TXN_VOLUME_OFF, t.volumeRaw)) return false;
  t.decimals = TXN_VOLUME_DECIMALS;
  memcpy(t.status, p + TXN_STATUS_OFF, TXN_STATUS_LEN);
  t.status[TXN_STATUS_LEN] = 0;
  if (t.status[0] < '0' || t.status[0] > '9' || t.status[1] < '0' || t.status[1] > '9') return false;
  t.done = t.status[1] == TXN_STATUS_DONE;
  // fp CHỈ dựa trên tiền+lít — bỏ qua trạng thái: evaluateReading() cần so được "cùng lần bơm, khác trạng thái"
  // (đang bơm -> xong vẫn phải cùng fp) với "khác lần bơm" (đổi tiền hoặc lít).
  uint32_t h = fnv1a(p + TXN_AMOUNT_OFF, TXN_AMOUNT_LEN);
  t.fp = fnv1a(p + TXN_VOLUME_OFF, TXN_VOLUME_LEN, h);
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

char ackDigitFor(const PumpTxn& t) {
  char c = t.status[1];
  if (c == TXN_STATUS_DONE || c == TXN_STATUS_NOZZLE_UP || c == TXN_STATUS_PRICE_CHANGED) return c;
  return QUERY_ACK_DEFAULT;
}

bool peekStatus(const char* p, uint8_t len, char* out) {
  if (len < TXN_STATUS_OFF + TXN_STATUS_LEN) return false;
  char a = p[TXN_STATUS_OFF], b = p[TXN_STATUS_OFF + 1];
  if (a < '0' || a > '9' || b < '0' || b > '9') return false;
  out[0] = a; out[1] = b; out[2] = 0;
  return true;
}
