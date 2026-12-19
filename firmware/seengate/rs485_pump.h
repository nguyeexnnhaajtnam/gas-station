// DRIVER đọc chip trụ qua RS485: điều khiển DE/RE + Serial. Giao thức (khung, offset, parse) ở pump_protocol.h.
#pragma once
#include <Arduino.h>
#include "board.h"
#include "pump_protocol.h"

#define PUMP_RESPONSE_TIMEOUT_MS 150   // non-blocking; trụ chết không chặn vòng lặp
#define PUMP_DE_SETTLE_US        50

enum class BusResult : uint8_t { Busy, Ok, Timeout, BadFrame };

class PumpBus {
 public:
  void begin();
  void request(uint8_t addr, char cmd);   // gửi khung (chặn vài ms khi truyền), sau đó gọi poll()
  BusResult poll();                       // gọi liên tục trong loop()
  const char* payload() const { return reader_.data() + RSP_SKIP; }
  uint8_t payloadLen() const { return reader_.length() > RSP_SKIP ? reader_.length() - RSP_SKIP : 0; }

 private:
  FrameReader reader_;
  char sent_[8];        // payload đã gửi — để bỏ qua echo nếu RE không bị khoá khi phát
  bool busy_ = false;
  uint32_t sentAt_ = 0;
};
