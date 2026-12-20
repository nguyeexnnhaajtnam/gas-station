// SEENGATE MASTER firmware — đọc trụ qua RS485, lưu SD, POST lên backend.
// Build/nạp: xem firmware/README.md. Bối cảnh: CLAUDE.md §7b, §10.
#include <SPI.h>
#include <SD.h>
#include <Ethernet.h>
#include <Wire.h>
#include <avr/wdt.h>

#include "board.h"
#include "config.h"
#include "log.h"
#include "rtc_clock.h"
#include "rs485_pump.h"
#include "txqueue.h"
#include "uploader.h"
#include "poller.h"

// DHCP của thư viện Ethernet là CHẶN: lúc chờ, vòng quét trụ đứng (§12.2 "quét không bao giờ đợi mạng").
// -> PRODUCTION DÙNG IP TĨNH (/HETHONG/NET.TXT). DHCP chỉ để dev / lần lắp đầu để đọc thông số mạng.
// Khi DHCP thất bại: lần thử lại dùng timeout ngắn hơn và giãn dần (30 s -> 5 phút) để ít chặn quét.
#define DHCP_TIMEOUT_MS       6000    // lần đầu lúc boot (< watchdog 8s)
#define DHCP_RETRY_TIMEOUT_MS 2500    // các lần thử lại khi đang chạy
#define DHCP_RESPONSE_MS      1000
#define NET_RETRY_MS          30000UL
#define NET_RETRY_MAX_MS      300000UL
#define STATUS_PRINT_MS       60000UL

// Mã lỗi khi khởi động = số lần nháy LED (lặp mãi) + dòng log trên Serial.
enum BootError : uint8_t { ERR_SD = 2, ERR_CONFIG = 3, ERR_QUEUE = 4 };

static byte mac[6];
static bool netUp = false;
static uint32_t lastNetTry = 0;
static uint32_t netRetryMs = NET_RETRY_MS;
static bool netEverTried = false;
static uint32_t lastStatus = 0;
static char cmdLine[32];
static uint8_t cmdLen = 0;

static void led(bool on) {
#if PIN_STATUS_LED >= 0
  digitalWrite(PIN_STATUS_LED, on ? HIGH : LOW);
#else
  (void)on;
#endif
}

static void blink(uint8_t times, uint16_t ms) {
  for (uint8_t i = 0; i < times; i++) { led(true); delay(ms); led(false); delay(ms); }
}

static void fatal(BootError code) {
  LOGF("LOI KHOI DONG %u - xem README (ma loi LED)", code);
  while (true) { blink(code, 200); delay(1200); }   // watchdog chưa bật -> đứng đây cho kỹ thuật thấy
}

// MAC W5500: không dùng MAC trên thẻ SD (placeholder giống nhau). Sinh từ stationCode, bit "locally administered".
static void makeMac() {
  uint32_t h = fnv1a(g_config.stationCode, strlen(g_config.stationCode));
  mac[0] = 0x02; mac[1] = 0x53;
  mac[2] = h >> 24; mac[3] = h >> 16; mac[4] = h >> 8; mac[5] = h;
}

static void networkBegin() {
  lastNetTry = millis();
  if (g_config.staticIp) {
    Ethernet.begin(mac, g_config.ip, g_config.dns, g_config.gateway, g_config.subnet);
    netUp = true;
  } else {
    netUp = Ethernet.begin(mac, netEverTried ? DHCP_RETRY_TIMEOUT_MS : DHCP_TIMEOUT_MS, DHCP_RESPONSE_MS) != 0;
  }
  netEverTried = true;
  if (Ethernet.hardwareStatus() == EthernetNoHardware) { LOGF("KHONG thay W5500 (CS=%d)", PIN_ETH_CS); netUp = false; return; }
  Ethernet.setRetransmissionTimeout(200);
  Ethernet.setRetransmissionCount(4);
  if (netUp) {
    netRetryMs = NET_RETRY_MS;
    IPAddress ip = Ethernet.localIP(), gw = Ethernet.gatewayIP(), dns = Ethernet.dnsServerIP(), sn = Ethernet.subnetMask();
    LOGF("mang: %u.%u.%u.%u (%s) -> %s:%u", ip[0], ip[1], ip[2], ip[3],
         g_config.staticIp ? "tinh" : "DHCP", g_config.host, g_config.port);
    LOGF("mang: gateway %u.%u.%u.%u  dns %u.%u.%u.%u  subnet %u.%u.%u.%u", gw[0], gw[1], gw[2], gw[3],
         dns[0], dns[1], dns[2], dns[3], sn[0], sn[1], sn[2], sn[3]);
    if (!g_config.staticIp) {
      // Ghim IP tĩnh (§12.3): chép dòng dưới vào /HETHONG/NET.TXT, ĐỔI ip sang một địa chỉ NGOÀI vùng DHCP của router.
      LOGF("mang: DHCP chi dung luc lap dat. Mau NET.TXT (doi ip ra ngoai vung DHCP): %u.%u.%u.%u|%u.%u.%u.%u|%u.%u.%u.%u|%u.%u.%u.%u",
           ip[0], ip[1], ip[2], ip[3], gw[0], gw[1], gw[2], gw[3], dns[0], dns[1], dns[2], dns[3], sn[0], sn[1], sn[2], sn[3]);
    }
  } else {
    LOGF("mang: DHCP that bai, thu lai sau %lus (production nen dung IP tinh NET.TXT)", netRetryMs / 1000);
  }
}

static void networkTick() {
  if (!netUp) {
    if (millis() - lastNetTry >= netRetryMs) {
      wdt_reset();
      networkBegin();
      if (!netUp && netRetryMs < NET_RETRY_MAX_MS) netRetryMs = min(netRetryMs * 2, NET_RETRY_MAX_MS);
    }
    return;
  }
  if (!g_config.staticIp) Ethernet.maintain();
}

static void printStatus() {
  ClockTime ct;
  char now[32] = "RTC loi";
  if (rtc::read(ct)) rtc::formatIso(ct, now, sizeof now);
  LOGF("== %s v" FW_VERSION " | %s | mang=%s | cho gui=%lu | da gui=%lu | HTTP cuoi=%d",
       g_config.stationCode, now, netUp ? "OK" : "MAT", (unsigned long)txq::main.pending(),
       (unsigned long)uploader::sentCount(), uploader::lastStatus());
  if (txq::bad.pending()) {
    LOGF("!!! CANH BAO: %lu giao dich trong /BAD (server tu choi). Khong mat: thu lai moi 15 phut, "
         "lenh R de thu ngay. Server thay qua heartbeat (DEVICE_BADQ).", (unsigned long)txq::bad.pending());
  }
  if (poller::reconMismatchCount() || txq::recon.pending()) {
    LOGF("!!! DOI SOAT: %lu lan lech/reset tu luc boot, %lu bien ban cho gui (/R)",
         (unsigned long)poller::reconMismatchCount(), (unsigned long)txq::recon.pending());
  }
  if (poller::gapFillTxnCount()) {
    LOGF("BU: %lu giao dich bu da tao tu luc boot (phat hien ngay sau x2, khong doi 15 phut)",
         (unsigned long)poller::gapFillTxnCount());
  }
  poller::printStatus();
}

// Heartbeat gửi về /api/v1/ingest/heartbeat — server dùng để cảnh báo DEVICE_BADQ / BACKLOG / OFFLINE.
static size_t buildHeartbeat(char* buf, size_t len) {
  ClockTime ct;
  bool rtcOk = rtc::read(ct);
  int n = snprintf_P(buf, len,
      PSTR("{\"stationId\":\"%s\",\"fw\":\"" FW_VERSION "\",\"uptimeS\":%lu,\"queued\":%lu,\"bad\":%lu,"
           "\"movedToBad\":%lu,\"reconOk\":%lu,\"reconMismatch\":%lu,\"reconPending\":%lu,\"unsettled\":%lu,"
           "\"gapFill\":%lu,\"pumpsOnline\":%u,\"pumpsTotal\":%u,\"rtcOk\":%S,\"lastHttp\":%d}"),
      g_config.stationCode, (unsigned long)(millis() / 1000), (unsigned long)txq::main.pending(),
      (unsigned long)txq::bad.pending(), (unsigned long)uploader::movedToBadCount(),
      (unsigned long)poller::reconOkCount(), (unsigned long)poller::reconMismatchCount(),
      (unsigned long)txq::recon.pending(), (unsigned long)poller::unsettledCommitCount(),
      (unsigned long)poller::gapFillTxnCount(), poller::onlineCount(),
      g_config.pumpCount, rtcOk ? PSTR("true") : PSTR("false"), uploader::lastStatus());
  return (n > 0 && n < (int)len) ? (size_t)n : 0;
}

// Lệnh qua Serial USB (115200, kết thúc bằng Enter):
//   S                         -> in trạng thái
//   R                         -> thử gửi lại /BAD ngay
//   T 2026-12-04 20:30:00     -> đặt giờ RTC (giờ Việt Nam)
static void handleCommand(char* line) {
  if (line[0] == 'S' || line[0] == 's') { printStatus(); return; }
  if (line[0] == 'R' || line[0] == 'r') {
    LOGF("thu lai %lu giao dich /BAD", (unsigned long)txq::bad.pending());
    uploader::retryBadNow();
    return;
  }
  if (line[0] == 'T' || line[0] == 't') {
    ClockTime ct;
    if (rtc::parse(line + 1, ct) && rtc::write(ct)) LOGF("RTC da dat");
    else LOGF("sai: T YYYY-MM-DD HH:MM:SS");
    return;
  }
  LOGF("lenh: S | R | T YYYY-MM-DD HH:MM:SS");
}

static void serialTick() {
  while (Serial.available()) {
    char c = (char)Serial.read();
    if (c == '\r' || c == '\n') {
      if (cmdLen) { cmdLine[cmdLen] = 0; handleCommand(cmdLine); cmdLen = 0; }
    } else if (cmdLen < sizeof cmdLine - 1) {
      cmdLine[cmdLen++] = c;
    }
  }
}

static void ledTick() {
  // Ưu tiên cao nhất: có giao dịch trong /BAD -> 3 chớp nhanh mỗi 2 giây.
  // Còn lại: nhịp chậm (1s) = bình thường; nhịp nhanh (200ms) = mất mạng hoặc còn giao dịch chưa gửi.
  uint32_t t = millis();
  if (txq::bad.pending()) {
    uint16_t phase = t % 2000;
    led(phase < 600 && (phase / 100) % 2 == 0);
    return;
  }
  uint16_t period = (netUp && txq::main.pending() == 0) ? 1000 : 200;
  led((t / period) % 2);
}

void setup() {
  MCUSR = 0;
  wdt_disable();   // sau reset do watchdog, WDT vẫn bật -> tắt ngay kẻo reset vòng

  Serial.begin(115200);
#if PIN_STATUS_LED >= 0
  pinMode(PIN_STATUS_LED, OUTPUT);
#endif
  pinMode(PIN_SPI_SS_HW, OUTPUT);
  pinMode(PIN_ETH_CS, OUTPUT); digitalWrite(PIN_ETH_CS, HIGH);   // nhả cả hai thiết bị SPI trước khi init
  pinMode(PIN_SD_CS, OUTPUT);  digitalWrite(PIN_SD_CS, HIGH);
#if defined(PUMP_DE_PORTD_BIT)
  LOGF("SEENGATE v" FW_VERSION " board=%s F_CPU=%lu bus=Serial%d DE=PD%d phat=%s", BOARD_SEENGATE ? "SEENGATE" : "Mega-dev",
       (unsigned long)F_CPU, PUMP_BUS, PUMP_DE_PORTD_BIT, PUMP_DE_TX_LEVEL == HIGH ? "HIGH" : "LOW");
#else
  LOGF("SEENGATE v" FW_VERSION " board=%s F_CPU=%lu bus=Serial%d DE=D%d phat=%s", BOARD_SEENGATE ? "SEENGATE" : "Mega-dev",
       (unsigned long)F_CPU, PUMP_BUS, PIN_RS485_DE, PUMP_DE_TX_LEVEL == HIGH ? "HIGH" : "LOW");
#endif

  rtc::begin();
  ClockTime ct;
  if (!rtc::read(ct)) LOGF("CANH BAO: RTC khong doc duoc / chua dat gio (lenh T)");

  if (!SD.begin(PIN_SD_CS)) fatal(ERR_SD);
  ConfigError err = loadConfig(g_config);
  if (err != ConfigError::None) {
    LOGF("config loi %u: kiem tra " PATH_DEVICE " (stationCode|apiKey) va " PATH_SOCOT, (unsigned)err);
    fatal(ERR_CONFIG);
  }
  LOGF("tram %s, %u tru, backend %s:%u", g_config.stationCode, g_config.pumpCount, g_config.host, g_config.port);
  // [Verified §14 mục 1]: capture chỉ thấy master gốc quét tối đa 8 trụ (địa chỉ 1-8). CHƯA rõ đây là giới hạn
  // cứng của giao thức hay chỉ là cấu hình máy demo (SD dump khác từng thấy MAXSLAVE=16) -> không ép cứng, chỉ
  // cảnh báo để kỹ thuật biết trước khi lắp trạm > 8 trụ (xem poller.h PUMP_COUNT_SOFT_MAX).
  if (g_config.pumpCount > PUMP_COUNT_SOFT_MAX)
    LOGF("CANH BAO: %u tru > %u - capture 2026-12-19 chua xac nhan giao thuc chay dung voi > 8 tru",
         g_config.pumpCount, PUMP_COUNT_SOFT_MAX);
  if (!txq::begin()) fatal(ERR_QUEUE);

  Ethernet.init(PIN_ETH_CS);
  makeMac();
  networkBegin();

  poller::begin();
  uploader::begin(buildHeartbeat);

  blink(3, 100);   // boot OK
  wdt_enable(WDTO_8S);
}

void loop() {
  wdt_reset();
  poller::tick();
  uploader::tick(netUp);
  networkTick();
  serialTick();
  ledTick();
  if (millis() - lastStatus >= STATUS_PRINT_MS) { lastStatus = millis(); printStatus(); }
}
