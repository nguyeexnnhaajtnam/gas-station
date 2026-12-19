// CHIP-TRỤ GIẢ để test MASTER trên bàn khi chưa có trụ thật.
// Board: Arduino Uno/Nano/Mega 16 MHz chuẩn + module MAX485 (nối DE và RE chung vào PIN_DE).
// Nối bus: A<->A, B<->B với bus RS485 của MASTER, chung GND.
//   Mega : RO -> RX1 (D19), DI -> TX1 (D18)
//   Uno  : RO -> D10, DI -> D11 (SoftwareSerial)
// Mở Serial Monitor 115200 để xem các "SALE" giả -> đối chiếu với backend.
//
// CÁC HẰNG SỐ GIAO THỨC PHẢI KHỚP firmware/seengate/pump_protocol.h
#define PUMP_BAUD        9600
#define PUMP_ADDR_WIDTH  2
#define STATUS_DONE      '1'
#define STATUS_ACTIVE    '0'
#define VOLUME_DECIMALS  3
#define TOTAL_DECIMALS   2        // lệnh 6: đồng hồ tổng 9 chữ số, đơn vị 0,01 L
#define TOTAL_START_ML   123456780UL   // đồng hồ tổng ban đầu (123.456,78 L)

// Thử đối soát lớp 4: cứ mỗi SIM_MISS_EVERY lần bơm thì có thêm 1 lần bơm "ẩn" (SIM_MISS_ML) chạy qua đồng hồ
// tổng + số đếm nhưng MASTER không thấy (giống 2 lần bơm sát nhau giữa 2 lần poll). 0 = tắt.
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
  uint32_t volume;        // lit * 10^VOLUME_DECIMALS
  uint32_t target;
  uint16_t price;
  char status;
  uint32_t nextEvent;     // millis
  uint32_t sales;
  uint32_t totalMl;       // đồng hồ tổng (mL)
  uint32_t counter;       // số lần bơm luỹ kế (kể cả lần "ẩn")
  uint32_t doneSec;       // giờ kết thúc lần bơm (thoiGian đứng yên khi đã xong)
  uint8_t unsettled;      // số lần đọc còn lại trả số chưa chốt
};

static SimPump pumps[SIM_PUMP_COUNT];
static const uint16_t PRICES[] = {19850, 20120, 21500, 21500};
static char rx[16];
static uint8_t rxLen = 0;
static bool inFrame = false;

static void timeString(char* out, uint32_t sec) {   // thoiGian[12]: ddMMyyHHmmss giả lập từ millis
  uint32_t s = sec + 20UL * 3600;   // bắt đầu 20:00:00
  sprintf(out, "041226%02lu%02lu%02lu", (s / 3600) % 24, (s / 60) % 60, s % 60);
}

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

static void simulate(uint8_t i) {
  SimPump& p = pumps[i];
  uint32_t now = millis();
  if (p.status == STATUS_DONE) {
    if ((int32_t)(now - p.nextEvent) < 0) return;
    // bắt đầu lần bơm mới: số về 0
    p.status = STATUS_ACTIVE;
    p.amount = 0;
    p.volume = 0;
    p.target = (uint32_t)random(5, 31) * 10000UL;   // 50k..300k
    p.nextEvent = now;
    return;
  }
  if ((int32_t)(now - p.nextEvent) < 0) return;
  p.nextEvent = now + 200;
  p.amount = min(p.amount + 7000UL, p.target);
  p.volume = (uint32_t)((uint64_t)p.amount * 1000UL / p.price);
  if (p.amount >= p.target) {
    p.status = STATUS_DONE;
    p.doneSec = now / 1000;
    p.unsettled = SIM_UNSETTLED_READS;
    p.sales++;
    p.counter++;
    p.totalMl += p.volume;   // VOLUME_DECIMALS = 3 -> volume là mL
#if SIM_MISS_EVERY > 0
    if (p.sales % SIM_MISS_EVERY == 0) {
      p.totalMl += SIM_MISS_ML;
      p.counter++;
      Serial.print(F("SIM: lan bom AN (master se lo) tru "));
      Serial.print(SIM_FIRST_ADDR + i);
      Serial.print(F(" mL="));
      Serial.println(SIM_MISS_ML);
    }
#endif
    p.nextEvent = now + random(8000, 20000);       // nghỉ giữa hai lần bơm
    Serial.print(F("SALE tru "));
    Serial.print(SIM_FIRST_ADDR + i);
    Serial.print(F(" tien="));
    Serial.print(p.amount);
    Serial.print(F(" lit="));
    Serial.print(p.volume / 1000);
    Serial.print('.');
    char frac[4];
    sprintf(frac, "%03lu", p.volume % 1000);
    Serial.println(frac);
  }
}

static void handleFrame() {
  rx[rxLen] = 0;
  if (rxLen < PUMP_ADDR_WIDTH + 1) return;
  char cmd = rx[rxLen - 1];
  rx[rxLen - 1] = 0;
  int addr = atoi(rx);
  int i = addr - SIM_FIRST_ADDR;
  if (i < 0 || i >= SIM_PUMP_COUNT) return;   // không phải trụ của mình
  SimPump& p = pumps[i];
  char out[40];
  if (cmd == '3') {
    char t[13];
    bool done = p.status == STATUS_DONE;
    timeString(t, done ? p.doneSec : millis() / 1000);
    uint32_t amount = p.amount, volume = p.volume;
    if (done && p.unsettled > 0) {        // số chưa chốt: hụt một chút, lần đọc sau mới đúng
      p.unsettled--;
      amount = amount > SIM_UNSETTLED_VND ? amount - SIM_UNSETTLED_VND : 0;
      volume = (uint32_t)((uint64_t)amount * 1000UL / p.price);
    }
    sprintf(out, "%08lu%08lu%c%c%s", amount, volume, '0' + VOLUME_DECIMALS, p.status, t);
    send(out);
  } else if (cmd == '4') {
    sprintf(out, "%05u", p.price);
    send(out);
  } else if (cmd == '6') {   // đồng hồ tổng chạy theo lít thật: đang bơm thì cộng cả phần đã ra
    uint32_t ml = p.totalMl;
    if (p.status != STATUS_DONE) ml += p.volume;
    sprintf(out, "%09lu", (unsigned long)(ml / 10));
    send(out);
  } else if (cmd == '7') {
    sprintf(out, "%09lu", (unsigned long)p.counter);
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
    pumps[i] = SimPump{0, 0, 0, PRICES[i % 4], STATUS_DONE, millis() + 3000UL * (i + 1), 0,
                       TOTAL_START_ML + 1000000UL * i, 500UL * i, 0, 0};
  }
  Serial.println(F("pump_sim san sang"));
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
