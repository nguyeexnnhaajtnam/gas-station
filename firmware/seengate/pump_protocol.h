// GIAO THỨC đọc chip trụ qua RS485 — phần thuần (không đụng Serial), test được trên máy tính.
// [Unknown] Khung <addr lệnh> là GIẢ THUYẾT (CLAUDE.md §4/§10H) — sửa các hằng số này sau khi capture bus thật.
// Simulator (firmware/pump_sim) có bản sao các hằng số này: sửa ở đây thì sửa cả bên đó.
#pragma once
#include "pgm_compat.h"

// ===================== PROTOCOL — chờ capture =====================
#ifndef PUMP_BAUD
#define PUMP_BAUD 9600              // [Unknown]
#endif
#ifndef PUMP_ADDR_WIDTH
#define PUMP_ADDR_WIDTH 2           // [Unknown] 2 = "<013>" (trụ 1, lệnh 3); 1 = "<13>" (không đệm 0, mơ hồ khi addr>=10)
#endif
#define CMD_READ_TXN   '3'
#define CMD_READ_PRICE '4'

#define RSP_SKIP        0           // số ký tự đầu payload cần bỏ (nếu trụ echo địa chỉ)
// Lệnh 3: < tien[8] lit[8] dauCham[1] trangThai[1] thoiGian[12] >  (offset tính trong payload, sau '<')
#define TXN_AMOUNT_OFF  0
#define TXN_AMOUNT_LEN  8
#define TXN_VOLUME_OFF  8
#define TXN_VOLUME_LEN  8
#define TXN_DOT_OFF     16          // dauCham: hiểu là SỐ CHỮ SỐ THẬP PHÂN của lit (vd '3' -> 00005581 = 5.581) [Unknown]
#define TXN_STATUS_OFF  17
#define TXN_STATUS_LEN  1           // [Unknown] khách báo mã 584/253 -> có thể là 3
#define TXN_TIME_OFF    18
#define TXN_TIME_LEN    12
#define TXN_MIN_LEN     30
#define TXN_STATUS_DONE "1"         // [Unknown] giá trị trangThai = "đã bơm xong"; mọi giá trị khác = đang bơm/chờ
// Lệnh 4: < gia[5] >  ("ký tự 2–6" tính cả '<')
#define PRICE_OFF       0
#define PRICE_LEN       5

// ---- Đồng hồ tổng + số đếm: STUB, chờ capture (CLAUDE.md §7d, 5 câu hỏi) ----
// Dùng cho đối soát lớp 4: Σ lít các giao dịch đã chốt phải = Δ đồng hồ tổng.
#ifndef PUMP_HAS_TOTALIZER
#define PUMP_HAS_TOTALIZER 1        // 0 = tắt đối soát (trụ không trả lệnh 6 đúng như giả thuyết)
#endif
#define CMD_READ_TOTAL  '6'         // [Unknown] tổng tích luỹ hay tổng ca (reset)?
#define TOTAL_OFF       0           // "9 ký tự, vị trí 2–10" tính cả '<'
#define TOTAL_LEN       9
#define TOTAL_DECIMALS  2           // [Unknown] độ phân giải: 2 = 0,01 L
#ifndef PUMP_HAS_COUNTER
#define PUMP_HAS_COUNTER 0          // [Unknown] lệnh 7 là TIỀN hay SỐ ĐẾM lần bơm -> tắt tới khi capture
#endif
#define CMD_READ_COUNT  '7'
#define COUNT_OFF       0
#define COUNT_LEN       9
#define PUMP_FRAME_MAX  48
// ==================================================================

struct PumpTxn {
  uint32_t amount;       // tiền (VND)
  uint32_t volumeRaw;    // lit dạng số nguyên, chia 10^decimals
  uint8_t decimals;
  bool done;
  char status[TXN_STATUS_LEN + 1];
  char time[TXN_TIME_LEN + 1];
  uint32_t fp;           // fingerprint (tiền+lit+dauCham+thoiGian) — chống ghi trùng sau reboot
};

// Gom từng byte nhận được thành khung "<...>". Rác ngoài khung bị bỏ; '<' giữa chừng = bắt đầu lại khung mới.
class FrameReader {
 public:
  enum class Feed : uint8_t { More, Frame, Overflow };
  void reset() { len_ = 0; inFrame_ = false; buf_[0] = 0; }
  Feed feed(char c);
  const char* data() const { return buf_; }        // nội dung giữa '<' và '>' (đã kết thúc bằng 0)
  uint8_t length() const { return len_; }

 private:
  char buf_[PUMP_FRAME_MAX + 1] = {0};
  uint8_t len_ = 0;
  bool inFrame_ = false;
};

uint8_t formatAddr(uint8_t addr, char* out);       // ghi địa chỉ theo PUMP_ADDR_WIDTH, trả số ký tự
bool parseTxn(const char* p, uint8_t len, PumpTxn& out);
bool parsePrice(const char* p, uint8_t len, uint32_t& price);
bool parseTotalizer(const char* p, uint8_t len, uint32_t& total);   // đơn vị 10^-TOTAL_DECIMALS lít
bool parseCounter(const char* p, uint8_t len, uint32_t& count);
void formatScaled(uint32_t raw, uint8_t decimals, char* out, size_t len);  // 5581,3 -> "5.581"
