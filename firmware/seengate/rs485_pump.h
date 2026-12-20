// DRIVER đọc chip trụ qua RS485: điều khiển DE/RE + Serial. Giao thức (khung, offset, parse) ở pump_protocol.h.
#pragma once
#include <Arduino.h>
#include "board.h"
#include "pump_protocol.h"

// [Verified §14 mục 7]: trụ thật trả lời sau 16,5-19,6 ms -> 50ms là ~2,5x biên an toàn (không phải đoán 150ms cũ).
#define PUMP_RESPONSE_TIMEOUT_MS 50    // non-blocking; trụ chết không chặn vòng lặp
#define PUMP_DE_SETTLE_US        50

enum class BusResult : uint8_t { Busy, Ok, Timeout, BadFrame };

class PumpBus {
 public:
  void begin();
  // sDigit: hậu tố "S<digit>" — MỌI câu hỏi đều có (xem pump_protocol.h). Mặc định QUERY_ACK_DEFAULT ('0').
  void request(uint8_t addr, char cmd, char sDigit = QUERY_ACK_DEFAULT);   // gửi khung (chặn vài ms), rồi poll()
  BusResult poll();                       // gọi liên tục trong loop()
  // Trụ echo lại địa chỉ ở đầu MỌI phản hồi (lệnh 3/4/7) — [Verified §14]. Bỏ qua đúng số ký tự ĐÃ GỬI cho địa
  // chỉ này (1 hoặc 2 chữ số tuỳ addr >= 10), không dùng hằng số cố định: an toàn cho cả trụ địa chỉ >= 10 dù
  // cách đánh địa chỉ 2 chữ số vẫn còn là [Unknown] (CLAUDE.md §14).
  const char* payload() const { return reader_.data() + addrLen_; }
  uint8_t payloadLen() const { return reader_.length() > addrLen_ ? reader_.length() - addrLen_ : 0; }

 private:
  FrameReader reader_;
  char sent_[8];        // payload đã gửi — để bỏ qua echo nếu RE không bị khoá khi phát
  uint8_t addrLen_ = 0;  // số ký tự địa chỉ trong lần request() gần nhất
  bool busy_ = false;
  uint32_t sentAt_ = 0;
};
