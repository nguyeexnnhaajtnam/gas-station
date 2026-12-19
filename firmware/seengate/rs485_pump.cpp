#include "rs485_pump.h"

// Chân DE/RE: mặc định qua số Arduino (PIN_RS485_DE). Dự phòng: -DPUMP_DE_PORTD_BIT=n lái thẳng bit n của PORTD
// (cho chân không có số Arduino trên Mega, vd PD6). sbi/cbi trên PORTD là nguyên tử -> không đụng RX1/TX1 (PD2/PD3).
#if defined(PUMP_DE_PORTD_BIT)
static inline void deInit() { DDRD |= _BV(PUMP_DE_PORTD_BIT); }
static inline void deWrite(uint8_t level) {
  if (level == HIGH) PORTD |= _BV(PUMP_DE_PORTD_BIT);
  else PORTD &= (uint8_t)~_BV(PUMP_DE_PORTD_BIT);
}
#else
static inline void deInit() { pinMode(PIN_RS485_DE, OUTPUT); }
static inline void deWrite(uint8_t level) { digitalWrite(PIN_RS485_DE, level); }
#endif

void PumpBus::begin() {
  deInit();
  deWrite(PUMP_DE_RX_LEVEL);   // mặc định nghe
  PUMP_SERIAL.begin(PUMP_BAUD);
}

void PumpBus::request(uint8_t addr, char cmd) {
  while (PUMP_SERIAL.available()) PUMP_SERIAL.read();   // bỏ rác còn sót
  uint8_t n = formatAddr(addr, sent_);
  sent_[n++] = cmd;
  sent_[n] = 0;

  deWrite(PUMP_DE_TX_LEVEL);
  delayMicroseconds(PUMP_DE_SETTLE_US);
  PUMP_SERIAL.write('<');
  PUMP_SERIAL.write((const uint8_t*)sent_, n);
  PUMP_SERIAL.write('>');
  PUMP_SERIAL.flush();               // AVR core: chờ byte cuối ra khỏi thanh ghi dịch
  deWrite(PUMP_DE_RX_LEVEL);

  reader_.reset();
  busy_ = true;
  sentAt_ = millis();
}

BusResult PumpBus::poll() {
  if (!busy_) return BusResult::Timeout;
  while (PUMP_SERIAL.available()) {
    switch (reader_.feed((char)PUMP_SERIAL.read())) {
      case FrameReader::Feed::Frame:
        if (strcmp(reader_.data(), sent_) == 0) continue;   // echo của chính mình
        busy_ = false;
        return BusResult::Ok;
      case FrameReader::Feed::Overflow:
        busy_ = false;
        return BusResult::BadFrame;
      case FrameReader::Feed::More:
        break;
    }
  }
  if (millis() - sentAt_ > PUMP_RESPONSE_TIMEOUT_MS) { busy_ = false; return BusResult::Timeout; }
  return BusResult::Busy;
}
