// FAKE EthernetClient — nối vào backend giả trong fake_hw (fake::server). Chỉ các method uploader.cpp gọi.
#pragma once
#include <Arduino.h>
#include <IPAddress.h>

class EthernetClient {
 public:
  void setConnectionTimeout(uint16_t ms) { timeout_ = ms; }
  int connect(const char* host, uint16_t port);   // mạng hỏng: tua đồng hồ đúng timeout (code thật chặn chừng đó)
  uint8_t connected();
  int available();
  int read();
  size_t write(const uint8_t* buf, size_t n);
  void stop();

 private:
  uint16_t timeout_ = 1000;
  int id_ = -1;   // phiên trong fake::server, -1 = không có
};
