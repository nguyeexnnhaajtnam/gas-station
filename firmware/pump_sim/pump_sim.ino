// CHIP-TRỤ GIẢ để test MASTER trên bàn khi chưa có trụ thật.
// Board: Arduino Uno/Nano/Mega 16 MHz chuẩn + module MAX485 (nối DE và RE chung vào PIN_DE).
// Nối bus: A<->A, B<->B với bus RS485 của MASTER, chung GND.
//   Mega : RO -> RX1 (D19), DI -> TX1 (D18)
//   Uno  : RO -> D10, DI -> D11 (SoftwareSerial)
// Mở Serial Monitor 115200 để xem các "SALE" giả -> đối chiếu với backend.
//
// Khung giống trụ thật bắt được qua capture RS485 2026-12-19 (CLAUDE.md §14) — KHÔNG còn là giả thuyết.
// CÁC HẰNG SỐ GIAO THỨC PHẢI KHỚP firmware/seengate/pump_protocol.h
#define PUMP_BAUD        115200
#define PUMP_ADDR_WIDTH  1
#define STATUS_PUMPING   '8'
#define STATUS_DONE      '2'
#define STATUS_IDLE      '0'
#define VOLUME_DECIMALS  2        // [Verified] lít luôn 2 số lẻ trong khung lệnh 3
#define TOTAL_START_ML   123456780UL   // đồng hồ tổng ban đầu (123.456,780 L) — lệnh 7 trả thẳng đơn vị mL

// Thử đối soát lớp 4: cứ mỗi SIM_MISS_EVERY lần bơm thì có thêm 1 lần bơm "ẩn" (SIM_MISS_ML) chạy qua đồng hồ
// tổng nhưng MASTER không thấy (giống 2 lần bơm sát nhau giữa 2 lần poll). 0 = tắt.
// MASTER phải báo LECH doi soat (~ +SIM_MISS_ML) trong vòng 15 phút.
#define SIM_MISS_EVERY   0
#define SIM_MISS_ML      2000UL

// Thử đọc-kép xác nhận (§12.2): ngay sau "xong", SIM_UNSETTLED_READS lần đọc lệnh 3 đầu tiên trả số CHƯA CHỐT
// (thiếu SIM_UNSETTLED_VND, giống 19980 thay vì 20000). MASTER phải chốt số ĐÚNG. 0 = tắt.
#ifndef SIM_UNSETTLED_READS
#define SIM_UNSETTLED_READS 0
#endif
#define SIM_UNSETTLED_VND   20UL

#define SIM_FIRST_ADDR   1
#define SIM_PUMP_COUNT   4        // giả lập trụ 1..4; các địa chỉ khác im lặng (MASTER sẽ báo offline)
#define PIN_DE           2

#if defined(__AVR_ATmega2560__)
  #define BUS Serial1
#else
  #include <SoftwareSerial.h>
  SoftwareSerial BUS(10, 11);
#endif

struct SimPump {
  uint32_t amount;        // VND
  uint32_t volume;        // lít * 100 (VOLUME_DECIMALS = 2)
  uint32_t target;
  uint16_t price;
  char status;
  uint32_t nextEvent;     // millis
  uint32_t sales;
  uint32_t totalMl;       // đồng hồ tổng (mL)
  uint32_t doneSec;       // chỉ để log, khung thật KHÔNG mang giờ
  uint8_t unsettled;      // số lần đọc còn lại trả số chưa chốt
};

static SimPump pumps[SIM_PUMP_COUNT];
static const uint16_t PRICES[] = {19850, 20120, 21500, 21500};
static char rx[16];
static uint8_t rxLen = 0;
static bool inFrame = false;

static void send(const char* payload) {
  delay(2);                        // cho MASTER kịp nhả DE
  digitalWrite(PIN_DE, HIGH);
  delayMicroseconds(50);
  BUS.write('<');
  BUS.print(payload);
  BUS.write('>');
  BUS.flush();
  digitalWrite(PIN_DE, LOW);
}

// Mã hoá 1 trường 8 ký tự kiểu lệnh 3: hàng đơn vị đứng TRƯỚC, vị trí không có chữ số -> ':' (KHÔNG phải '0').
// value == 0 -> cả 8 ký tự đều ':' (giống "màn hình vừa xoá về 0" bắt được trong capture).
static void encode8(uint32_t value, char* out) {
  for (uint8_t i = 0; i < 8; i++) {
    if (value == 0) { out[i] = ':'; continue; }
    out[i] = (char)('0' + value % 10);
    value /= 10;
  }
}

static void simulate(uint8_t i) {
  SimPump& p = pumps[i];
  uint32_t now = millis();
  if (p.status == STATUS_IDLE || p.status == STATUS_DONE) {
    if ((int32_t)(now - p.nextEvent) < 0) return;
    if (p.status == STATUS_DONE) { p.status = STATUS_IDLE; p.amount = 0; p.volume = 0; p.nextEvent = now; return; }
    // bắt đầu lần bơm mới
    p.status = STATUS_PUMPING;
    p.amount = 0;
    p.volume = 0;
    p.target = (uint32_t)random(5, 31) * 10000UL;   // 50k..300k
    p.nextEvent = now;
    return;
  }
  if ((int32_t)(now - p.nextEvent) < 0) return;
  p.nextEvent = now + 200;
  p.amount = min(p.amount + 7000UL, p.target);
  p.volume = (uint32_t)((uint64_t)p.amount * 100UL / p.price);   // VOLUME_DECIMALS = 2
  if (p.amount >= p.target) {
    p.status = STATUS_DONE;
    p.doneSec = now / 1000;
    p.unsettled = SIM_UNSETTLED_READS;
    p.sales++;
    p.totalMl += p.volume * 10UL;   // volume đơn vị 0,01 L -> mL
#if SIM_MISS_EVERY > 0
    if (p.sales % SIM_MISS_EVERY == 0) {
      p.totalMl += SIM_MISS_ML;
      Serial.print(F("SIM: lan bom AN (master se lo) tru "));
      Serial.print(SIM_FIRST_ADDR + i);
      Serial.print(F(" mL="));
      Serial.println(SIM_MISS_ML);
    }
#endif
    p.nextEvent = now + random(8000, 20000);       // nghỉ giữa hai lần bơm (trạng thái DONE hiện số vừa chốt)
    Serial.print(F("SALE tru "));
    Serial.print(SIM_FIRST_ADDR + i);
    Serial.print(F(" tien="));
    Serial.print(p.amount);
    Serial.print(F(" lit="));
    Serial.print(p.volume / 100);
    Serial.print('.');
    char frac[3];
    sprintf(frac, "%02lu", p.volume % 100);
    Serial.println(frac);
  }
}

static void handleFrame() {
  // "<A[A] c S d>": địa chỉ PUMP_ADDR_WIDTH ký tự, lệnh, 'S', 1 chữ số ack — MỌI câu hỏi đều có hậu tố này.
  rx[rxLen] = 0;
  if (rxLen < PUMP_ADDR_WIDTH + 3 || rx[rxLen - 2] != 'S') return;
  char cmd = rx[rxLen - 3];
  rx[rxLen - 3] = 0;
  int addr = atoi(rx);
  int i = addr - SIM_FIRST_ADDR;
  if (i < 0 || i >= SIM_PUMP_COUNT) return;   // không phải trụ của mình
  SimPump& p = pumps[i];
  char addrOut[3];
  snprintf(addrOut, sizeof addrOut, "%d", addr);
  char out[32];
  if (cmd == '3') {
    char a8[9], v8[9];
    uint32_t amount = p.amount, volume = p.volume;
    bool done = p.status == STATUS_DONE;
    if (done && p.unsettled > 0) {        // số chưa chốt: hụt một chút, lần đọc sau mới đúng
      p.unsettled--;
      amount = amount > SIM_UNSETTLED_VND ? amount - SIM_UNSETTLED_VND : 0;
      volume = (uint32_t)((uint64_t)amount * 100UL / p.price);
    }
    encode8(amount, a8); a8[8] = 0;
    encode8(volume, v8); v8[8] = 0;
    snprintf(out, sizeof out, "%s%s%s%c%c", addrOut, a8, v8, '0' /* cờ [Unknown], §14 */, p.status);
    send(out);
  } else if (cmd == '4') {
    snprintf(out, sizeof out, "%s%05uS0", addrOut, p.price);
    send(out);
  } else if (cmd == '7') {   // đồng hồ tổng: chạy theo lít thật, đang bơm thì cộng cả phần đã ra
    uint32_t ml = p.totalMl;
    if (p.status == STATUS_PUMPING) ml += p.volume * 10UL;
    snprintf(out, sizeof out, "%s%09luS0", addrOut, (unsigned long)ml);
    send(out);
  }
}

void setup() {
  Serial.begin(115200);
  BUS.begin(PUMP_BAUD);
  pinMode(PIN_DE, OUTPUT);
  digitalWrite(PIN_DE, LOW);
  randomSeed(analogRead(A0));
  for (uint8_t i = 0; i < SIM_PUMP_COUNT; i++) {
    pumps[i] = SimPump{0, 0, 0, PRICES[i % 4], STATUS_IDLE, millis() + 3000UL * (i + 1), 0,
                       TOTAL_START_ML + 1000000UL * i, 0, 0};
  }
  Serial.println(F("pump_sim san sang (giao thuc that, capture 2026-12-19)"));
}

void loop() {
  while (BUS.available()) {
    char c = (char)BUS.read();
    if (c == '<') { inFrame = true; rxLen = 0; continue; }
    if (!inFrame) continue;
    if (c == '>') { inFrame = false; handleFrame(); continue; }
    if (rxLen < sizeof rx - 1) rx[rxLen++] = c; else inFrame = false;
  }
  for (uint8_t i = 0; i < SIM_PUMP_COUNT; i++) simulate(i);
}
