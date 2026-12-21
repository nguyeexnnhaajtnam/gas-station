// TEST TÍCH HỢP trên máy tính cho state machine firmware: chạy CODE THẬT của poller.cpp, uploader.cpp, rs485_pump.cpp,
// txqueue.cpp, config.cpp, rtc_clock.cpp, log.cpp (+ fw_logic/pump_protocol/clock_time) trên phần cứng GIẢ ở
// test/host/ (millis tua được, bus RS485 nối trụ giả có kịch bản, SD = thư mục tạm, DS1307 giả, backend HTTP giả).
// Driver lặp poller::tick()/uploader::tick() và tua millis() 1 ms mỗi vòng, như loop() trong seengate.ino
// (seengate.ino KHÔNG được biên dịch ở đây: setup() được dựng lại trong boot()).
//
// Mỗi test chạy trong một TIẾN TRÌNH riêng (main tự gọi lại chính nó) -> biến toàn cục của các module luôn sạch.
// "Reboot" trong một test = chạy lại trình tự khởi động trên cùng thư mục SD.
//
// GIỚI HẠN — harness này KHÔNG phủ (để Tầng 3, chạy trên phần cứng):
//   - int 16-bit của AVR: trên máy tính int là 32-bit, tràn số kiểu AVR không lộ ra ở đây;
//   - timing/điện RS485 thật (DE/RE, echo, nhiễu, baud), độ trễ trả lời của chip trụ thật;
//   - quirk của W5500 (socket, retransmission) và thẻ SD/FAT thật (tên 8.3, ghi dở khi mất điện giữa sector);
//   - watchdog, RAM 8 KB / stack, flash (PSTR) — chỉ avr-g++ + phần cứng mới đo được;
//   - giao thức trụ là GIẢ THUYẾT (pump_protocol.h): trụ giả nói đúng giả thuyết đó, chưa phải trụ thật (§7d).
#include <Arduino.h>
#include <SD.h>
#include <filesystem>
#include <string>
#include <vector>
#include "fake_hw.h"
#include "config.h"
#include "txqueue.h"
#include "poller.h"
#include "uploader.h"
#include "rtc_clock.h"
#include "rs485_pump.h"

namespace fs = std::filesystem;

// ------------------------------------------------------------------ khung test
static int g_pass = 0, g_fail = 0;
static const char* g_test = "";
#define CHECK(cond) do { if (cond) g_pass++; else { g_fail++; \
  printf("  FAIL %s:%d: %s\n", g_test, __LINE__, #cond); } } while (0)
#define CHECK_EQ(a, b) do { auto _a = (a); auto _b = (b); if (_a == _b) g_pass++; else { g_fail++; \
  printf("  FAIL %s:%d: %s == %s  (%s vs %s)\n", g_test, __LINE__, #a, #b, str(_a).c_str(), str(_b).c_str()); } } while (0)
inline std::string str(const std::string& s) { return "\"" + s + "\""; }
inline std::string str(const char* s) { return str(std::string(s)); }
template <class T> inline std::string str(T v) { return std::to_string(v); }

typedef void (*TestFn)();
struct TestCase { const char* name; TestFn fn; };
static TestCase g_tests[64];
static int g_count = 0;
static void register_test(const char* n, TestFn f) { g_tests[g_count++] = {n, f}; }
#define TEST(name) static void name(); static struct name##_reg { name##_reg() { register_test(#name, name); } } name##_inst; static void name()

// ------------------------------------------------------------------ thiết bị giả
static const char* KEY = "sg_test_key_0001";
static std::string g_root;
static uint32_t g_maxBusGap = 0;   // khoảng lặng dài nhất giữa 2 khung trên bus (đo "quét có bị chặn không")

static size_t heartbeat(char* buf, size_t len) {
  int n = snprintf(buf, len, "{\"stationId\":\"%s\",\"fw\":\"" FW_VERSION "\",\"queued\":%lu}", g_config.stationCode,
                   (unsigned long)txq::main.pending());
  return n > 0 && (size_t)n < len ? (size_t)n : 0;
}

static void freshCard(uint8_t pumps = 2) {
  g_root = (fs::temp_directory_path() / (std::string("seengate_it_") + g_test)).string();
  std::error_code ec;
  fs::remove_all(g_root, ec);
  fs::create_directories(g_root);
  fake::sdMount(g_root);
  fake::sdWriteFile("/HETHONG/DEVICE.TXT", std::string("ST01|") + KEY + "\r\n");
  fake::sdWriteFile("/HETHONG/SOCOT.TXT", std::to_string(pumps) + "\n");
  for (uint8_t a = 1; a <= pumps; a++) fake::pump(a).present = true;
}

// = setup() của seengate.ino, phần không phụ thuộc mạng.
static void boot() {
  fake::sdMount(g_root);
  if (!SD.begin(PIN_SD_CS)) { printf("  SD.begin loi\n"); exit(3); }
  if (loadConfig(g_config) != ConfigError::None) { printf("  config loi\n"); exit(3); }
  if (!txq::begin()) { printf("  txq loi\n"); exit(3); }
  rtc::begin();
  poller::begin();
  uploader::begin(heartbeat);
}

// = loop(): quét + gửi, tua 1 ms mỗi vòng (connect() hỏng tự tua thêm đúng thời gian nó chặn).
static void run(uint32_t ms) {
  uint32_t end = millis() + ms, lastBus = fake::busRequests, lastBusAt = millis();
  while ((int32_t)(millis() - end) < 0) {
    poller::tick();
    uploader::tick(true);
    fake::advance(1);
    if (fake::busRequests != lastBus) {
      uint32_t gap = millis() - lastBusAt;
      if (gap > g_maxBusGap) g_maxBusGap = gap;
      lastBus = fake::busRequests;
      lastBusAt = millis();
    }
  }
}

// Một lần bơm MASTER nhìn thấy: nhấc cò, bơm một lúc, gác cò với lượng cho trước.
static void sale(uint8_t addr, uint32_t volMl) {
  fake::pump(addr).start();
  run(1500);
  fake::pump(addr).finishWith(volMl);
  run(1500);
}

static std::vector<fake::Post> txPosts() {
  std::vector<fake::Post> out;
  for (auto& p : fake::server().posts) if (p.path == "/api/v1/ingest/transaction") out.push_back(p);
  return out;
}
static std::vector<std::string> reconWith(const char* status, const char* dispenser = nullptr) {
  std::vector<std::string> out;
  for (auto& b : fake::server().recon)
    if (fake::jsonField(b, "status") == status && (!dispenser || fake::jsonField(b, "dispenser") == dispenser)) out.push_back(b);
  return out;
}
static size_t reconNotOk() {
  size_t n = 0;
  for (auto& b : fake::server().recon) if (fake::jsonField(b, "status") != "OK") n++;
  return n;
}
static uint32_t seqOf(const std::string& txid) { return (uint32_t)strtoul(txid.substr(txid.rfind('-') + 1).c_str(), nullptr, 10); }
static PumpRecord record(uint8_t addr) {
  PumpRecord r{};
  txq::loadPumpRecord(addr, r);
  return r;
}

// ==================================================================== 1. bơm thường
TEST(normal_sale_saved_to_sd_first_then_sent_once) {
  freshCard();
  fake::server().up = false;                       // mạng chưa có: giao dịch phải nằm trên SD trước
  boot();
  run(2000);
  sale(1, 6450);                                   // 6,450 L x 20.000 = 129.000 đ
  auto q = fake::sdList("/Q");
  CHECK_EQ(q.size(), (size_t)1);
  std::string body;
  CHECK(fake::sdReadFile("/Q/" + (q.empty() ? std::string("x") : q[0]), body));
  CHECK_EQ(fake::jsonField(body, "amount"), std::string("129000"));
  CHECK_EQ(fake::jsonField(body, "volume"), std::string("6.45"));   // khung thật chỉ có 2 số lẻ (CLAUDE.md §14);
                                                                     // backend tự chuẩn hoá về 3 số lẻ phía server
  CHECK_EQ(fake::jsonField(body, "unitPrice"), std::string("20000"));
  CHECK_EQ(fake::jsonField(body, "deviceTxId").rfind("ST01-01-", 0), (size_t)0);
  CHECK(fake::jsonField(body, "finishedAt").find("+07:00") != std::string::npos);   // giờ từ DS1307 giả
  CHECK_EQ(txPosts().size(), (size_t)0);

  fake::server().up = true;
  run(10000);
  auto tx = txPosts();
  CHECK_EQ(tx.size(), (size_t)1);
  CHECK_EQ(fake::server().storedTx.size(), (size_t)1);
  if (!tx.empty()) {
    CHECK_EQ(tx[0].body, body);                    // gửi ĐÚNG từng byte đã lưu SD
    CHECK_EQ(tx[0].apiKey, std::string(KEY));
    CHECK_EQ(tx[0].contentType, std::string("application/json"));
  }
  CHECK_EQ(fake::sdList("/Q").size(), (size_t)0);  // 200 -> xoá khỏi SD
  run(20000);                                      // trụ đứng yên hiển thị giao dịch cũ: không chốt lại
  CHECK_EQ(txPosts().size(), (size_t)1);
  CHECK_EQ(fake::logCount("SALE ST01-01-"), 1);
  CHECK_EQ(fake::busBytesDropped, (uint32_t)0);    // DE luôn đúng chiều: không byte nào phát lúc đang nghe
  CHECK(Serial1.baud() == PUMP_BAUD || PUMP_BUS != 1);   // bus trụ = UART1 (sơ đồ Mach_Master)
  CHECK_EQ(PIN_RS485_DE, 38);                      // DE bus trụ = PD7/D38 (net Enable_1, netlist 2026-12-15), không phải D39
}

// ==================================================================== 2. idempotent
TEST(lost_response_resends_same_txid_server_keeps_one) {
  freshCard();
  boot();
  run(2000);                                       // heartbeat đầu đi xong
  fake::server().dropResponses = 1;                // server LƯU rồi mới đứt kết nối -> thiết bị không biết
  sale(1, 3000);
  run(15000);
  auto tx = txPosts();
  CHECK_EQ(tx.size(), (size_t)2);                  // gửi lại sau backoff
  if (tx.size() == 2) {
    CHECK_EQ(tx[0].txid, tx[1].txid);              // CÙNG txid, không đẻ txid mới
    CHECK_EQ(tx[0].body, tx[1].body);
  }
  CHECK_EQ(fake::server().storedTx.size(), (size_t)1);
  CHECK_EQ(fake::sdList("/Q").size(), (size_t)0);
  CHECK_EQ(uploader::sentCount(), (uint32_t)1);
}

TEST(power_cut_before_seq_saved_recommits_same_txid_after_reboot) {
  freshCard();
  boot();
  run(2000);
  sale(1, 2000);                                   // giao dịch 1: seq + fp đã lưu /SEQ
  run(3000);
  fake::sdFailWritePrefix = "/SEQ";                // giao dịch 2: vào /Q được nhưng KHÔNG lưu được seq (mất điện)
  sale(1, 2500);
  run(3000);
  CHECK(fake::logCount("khong luu duoc seq") >= 1);
  fake::sdFailWritePrefix.clear();
  boot();                                          // khởi động lại, trụ vẫn hiển thị giao dịch 2
  run(5000);
  auto tx = txPosts();
  CHECK_EQ(fake::server().storedTx.size(), (size_t)2);   // 2 giao dịch thật, không thành 3
  size_t second = 0;
  for (auto& p : tx) if (fake::jsonField(p.body, "amount") == "50000") second++;
  CHECK_EQ(second, (size_t)2);                     // giao dịch 2 gửi 2 lần ...
  if (tx.size() >= 3) CHECK_EQ(tx[1].txid, tx[2].txid);   // ... với cùng txid -> backend bỏ trùng
}

// close() của thư viện SD tự sync() trước khi đóng NHƯNG trả về void -> không cách nào biết sync() có thành
// công không qua API đó. FileQueue::enqueue() đọc lại để tự xác nhận — test này mô phỏng ĐÚNG lỗ hổng: close()
// "thành công" nhưng dữ liệu trên thẻ thực ra sai (thẻ rút ra / lỗi ghi giữa chừng, không có cách nào báo qua API).
TEST(silent_sd_corruption_detected_by_readback_not_acked_early) {
  freshCard();
  boot();
  run(2000);
  fake::sdCorruptNextWrite = true;    // lần ghi /Q kế tiếp sẽ "đóng file" bình thường nhưng nội dung trên thẻ sai
  sale(1, 1000);                      // 20.000 đ — nội bộ sale() đã chạy đủ lâu để vòng quét sau kịp tự thử lại
  run(1000);
  CHECK(fake::logCount("LOI ghi SD") >= 1);   // phát hiện ngay, KHÔNG coi là đã lưu
  CHECK_EQ(fake::server().storedTx.size(), (size_t)1);   // lần thử lại (vòng quét kế) thành công, đúng 1 giao dịch
  auto tx = txPosts();
  CHECK_EQ(tx.size(), (size_t)1);
  if (!tx.empty()) CHECK_EQ(fake::jsonField(tx[0].body, "amount"), std::string("20000"));
}

// ==================================================================== 3. lỡ giao dịch (double-miss)
// Lớp 2-3 của §7b (commitReconstructed, cờ "reconstructed") CHƯA CÓ trong firmware — chờ capture. Test khẳng định
// điều firmware HIỆN làm được: lần bơm lỡ KHÔNG mất im lặng — biên bản MISSING với độ lệch = đúng lượng lỡ.
TEST(missed_sale_between_polls_reported_as_missing) {
  freshCard();
  boot();
  run(3000);                                       // mở cửa sổ (lấy mốc) lúc rảnh
  CHECK(fake::logCount("tru 01: doi soat - lay moc") == 1);
  sale(1, 5000);                                   // lần MASTER thấy
  fake::pump(1).hiddenSale(2000);                  // lần bơm sát ngay sau, lọt giữa 2 lần poll
  run(RECON_INTERVAL_MS + 5000);
  auto miss = reconWith("MISSING", "01");
  CHECK_EQ(miss.size(), (size_t)1);
  if (!miss.empty()) {
    CHECK_EQ(fake::jsonField(miss[0], "diffMl"), std::string("2000"));
    CHECK_EQ(fake::jsonField(miss[0], "recordedMl"), std::string("5000"));
    CHECK_EQ(fake::jsonField(miss[0], "meterMl"), std::string("7000"));
    CHECK_EQ(fake::jsonField(miss[0], "sales"), std::string("1"));
    // Không còn lệnh số đếm riêng để đối chiếu (lệnh 7 giả thuyết cũ THỰC RA là đồng hồ tổng — CLAUDE.md §14):
    // PUMP_HAS_COUNTER giữ hạ tầng nhưng không còn ứng viên lệnh nào để bật, nên không test counterDelta ở đây nữa.
  }
  CHECK_EQ(reconWith("MISSING", "02").size(), (size_t)0);   // trụ không lỡ thì không báo
  CHECK(fake::logCount("!!! tru 01: MISSING") >= 1);
  CHECK_EQ(fake::sdList("/R").size(), (size_t)0);          // biên bản đã tới server, xoá khỏi SD
}

// ==================================================================== 4. reboot / mốc / bản ghi rách
// Từ khi có giao dịch BÙ (CLAUDE.md §14 mục 12/14.13): lần B (bơm lúc MASTER mất điện, không ai thấy) không còn
// chỉ là 1 dòng trong biên bản DOWNTIME_GAP — GapCheck "immediate" bắt được NGAY sau khi C (hiện trên màn hình
// lúc cắm lại) chốt bình thường, và B trở thành 1 giao dịch bù thật (tiền không mất, không chỉ ghi nhận lệch).
TEST(reboot_mid_window_recovers_hidden_sale_as_gap_fill_txn) {
  freshCard();
  boot();
  run(3000);
  sale(1, 3000);                      // A: 60.000đ, trước khi mất điện
  run(5000);
  // MASTER mất điện: không tick. Trụ vẫn bán: lần B không ai thấy, lần C còn hiện trên màn hình trụ.
  fake::pump(1).start();
  fake::advance(60000);
  fake::pump(1).finishWith(4000);     // B: 80.000đ, KHÔNG ai thấy lúc mất điện
  fake::pump(1).start();
  fake::advance(60000);
  fake::pump(1).finishWith(1500);     // C: 30.000đ, còn hiện trên màn hình lúc cắm lại
  fake::advance(5 * 60000);
  boot();
  CHECK(fake::logCount("tru 01: khoi phuc cua so doi soat") == 1);
  run(5000);
  CHECK(fake::logCount("BU(immediate)") >= 1);        // B được bù NGAY sau khi C chốt, không đợi đóng cửa sổ
  CHECK_EQ(reconWith("DOWNTIME_GAP", "01").size(), (size_t)0);   // không còn lệch để báo cáo — đã bù thành giao dịch
  auto tx = txPosts();
  CHECK_EQ(fake::server().storedTx.size(), (size_t)3);   // A, B (bù), C — không giao dịch nào chỉ "biến mất"
  size_t gapTxCount = 0, gapAmount = 0;
  for (auto& p : tx) if (fake::jsonField(p.body, "gapFill") == "true") {
    gapTxCount++;
    gapAmount = (size_t)atol(fake::jsonField(p.body, "amount").c_str());
  }
  CHECK_EQ(gapTxCount, (size_t)1);
  CHECK_EQ(gapAmount, (size_t)80000);                  // đúng lượng B: 4.000 mL x 20.000đ
  CHECK_EQ(poller::gapFillTxnCount(), (uint32_t)1);
  CHECK_EQ(reconWith("MISSING").size(), (size_t)0);
}

TEST(first_boot_only_baselines_no_false_alarm) {
  freshCard();
  fake::pump(1).finishWith(7000);                  // trụ đang hiển thị giao dịch từ trước khi lắp MASTER
  boot();
  run(2 * RECON_INTERVAL_MS + 10000);
  CHECK_EQ(fake::logCount("doi soat - lay moc"), 2);   // mỗi trụ lấy mốc đúng 1 lần
  CHECK_EQ(reconNotOk(), (size_t)0);
  CHECK_EQ(poller::reconMismatchCount(), (uint32_t)0);
  CHECK(poller::reconOkCount() >= 4);              // 2 trụ x 2 cửa sổ khớp
  CHECK_EQ(fake::server().storedTx.size(), (size_t)1);   // giao dịch đang hiển thị lúc lắp: gửi đúng 1 lần
}

static std::string recordLine(uint32_t seq, uint32_t gen, uint32_t startTotal) {
  PumpRecord r{};
  r.seq = seq; r.fp = 12345; r.gen = gen;
  r.win.open = true; r.win.index = 77; r.win.fromSec = fake::rtcNow() - 600; r.win.startTotal = startTotal;
  char line[160];
  formatPumpRecord(line, sizeof line, r);
  return line;
}
static std::string corrupt(std::string line) {   // đổi 1 chữ số của seq: checksum không còn khớp
  line[0] = line[0] == '9' ? '8' : (char)(line[0] + 1);
  return line;
}

TEST(torn_record_is_ignored_and_rebaselined) {
  freshCard();
  fake::sdWriteFile("/SEQ/P01A.TXT", corrupt(recordLine(5, 4, 1000)));   // mốc vô lý nếu bị tin -> MISSING khổng lồ
  boot();
  CHECK_EQ(fake::logCount("tru 01: khoi phuc cua so"), 0);
  run(3000);
  CHECK_EQ(fake::logCount("tru 01: doi soat - lay moc"), 1);
  sale(1, 1000);
  run(RECON_INTERVAL_MS + 5000);
  CHECK_EQ(reconNotOk(), (size_t)0);
  auto tx = txPosts();
  CHECK_EQ(tx.size(), (size_t)1);
  if (!tx.empty()) CHECK(seqOf(tx[0].txid) > 1000000);   // không có bản ghi -> seq theo giây RTC, không lùi về 6
}

TEST(torn_newest_slot_falls_back_to_older_record) {
  freshCard();
  uint32_t total = fake::pump(1).totalMl;   // lệnh 7 trả thẳng mL — không còn chia 10 như giả thuyết cũ
  fake::sdWriteFile("/SEQ/P01A.TXT", recordLine(10, 4, total));           // bản cũ hơn, còn tốt
  fake::sdWriteFile("/SEQ/P01B.TXT", corrupt(recordLine(11, 5, total)));  // bản mới nhất ghi dở
  boot();
  CHECK_EQ(fake::logCount("tru 01: khoi phuc cua so doi soat 77"), 1);
  run(3000);
  sale(1, 1000);
  run(5000);
  auto tx = txPosts();
  CHECK_EQ(tx.size(), (size_t)1);
  if (!tx.empty()) CHECK_EQ(seqOf(tx[0].txid), (uint32_t)11);           // tiếp từ bản A
  CHECK_EQ(reconNotOk(), (size_t)0);               // cửa sổ khôi phục đóng khớp (lít đã nằm trong Σ)
}

// Mã hoá 1 trường 8 ký tự kiểu lệnh 3 thật (đảo ngược, ':' = trống) — dùng để dựng gói kịch bản cho test dưới.
static std::string encode8(uint32_t value) {
  std::string out(8, ':');
  for (uint8_t i = 0; i < 8 && value; i++) { out[i] = (char)('0' + value % 10); value /= 10; }
  return out;
}
static std::string rawTxn(uint32_t amount, uint32_t volRaw, const char* status2) {
  return "1" + encode8(amount) + encode8(volRaw) + status2;
}
// Giao dịch vừa bị xoá: tiền/lít toàn ';' (§14 mục 5c/5e) — không suy ra số nào được, chỉ còn 2 ký tự trạng thái.
static std::string wipedTxn(const char* status2) {
  return "1" + std::string(16, ';') + status2;
}

// Replay kịch bản capture_20261219_162013.txt (CLAUDE.md §14 mục 8/14.8): bơm 2 lần liền tay, lần 1 (835.000đ /
// 16,70 L, giá 50.000đ/L) bị xoá (';') trước khi master kịp đọc số cuối — chỉ còn ảnh chụp lúc status vẫn "x8"
// (835.000/16,70, đúng hiện tượng thật "vẫn mang trạng thái 18" dù là số cuối). Dùng chênh đồng hồ tổng bù NGAY
// (không đợi 15 phút): kỳ vọng 16,705 L (đúng số đo thật trong capture, lệch rất nhỏ so với ảnh chụp 16,70 vì
// đồng hồ tổng có độ phân giải 1 mL còn màn hình lệnh 3 chỉ có 2 số lẻ). Lần 2 không bị ảnh hưởng: 590.000đ/11,80L.
TEST(replay_capture_20261219_double_sale_with_wiped_first_txn) {
  freshCard();
  fake::pump(1).price = 50000;
  fake::sdWriteFile("/SEQ/P01A.TXT", recordLine(0, 1, 100000));   // cửa sổ đã mở, mốc 100.000 mL, chưa giao dịch nào
  fake::pump(1).totalMl = 100000 + 16705;                          // đồng hồ tổng đã chạy qua đúng lần 1 bị lỡ
  // Soạn sẵn kịch bản TRƯỚC khi boot: nếu để model mặc định trả lời dù chỉ 1 lần (mặc định active=false => status
  // "...2" tiền 0), afterTxn() sẽ thấy pump rảnh ngay vòng đầu (reconAt đã lùi lịch ở begin()) và tự đóng cửa sổ
  // thành DOWNTIME_GAP trước khi kịch bản bên dưới kịp chạy — không phải điều test này muốn tái hiện.
  // Lần đọc cuối còn thấy được của lần 1: status "18" (flip=1, đang bơm) — ảnh chụp này phải được nhớ làm last18.
  fake::pump(1).script['3'].push_back(rawTxn(835000, 1670, "18"));
  // Lần đọc kế tiếp: giao dịch đã bị xoá, trạng thái "12" (flip=1, status[1]='2' = xong) nhưng tiền/lít toàn ';'.
  fake::pump(1).script['3'].push_back(wipedTxn("12"));
  boot();
  run(3000);   // đủ vài vòng quét để tiêu thụ cả 2 gói kịch bản + GapCheck đọc đồng hồ tổng

  auto gapTx = txPosts();
  CHECK_EQ(gapTx.size(), (size_t)1);
  if (!gapTx.empty()) {
    CHECK_EQ(fake::jsonField(gapTx[0].body, "amount"), std::string("835250"));    // 16,705 L x 50.000đ
    CHECK_EQ(fake::jsonField(gapTx[0].body, "volume"), std::string("16.71"));     // 16.705 làm tròn 2 số lẻ
    CHECK_EQ(fake::jsonField(gapTx[0].body, "gapFill"), std::string("true"));
    CHECK(gapTx[0].body.find("\"lastActiveAmount\":835000") != std::string::npos);
    CHECK(gapTx[0].body.find("\"lastActiveVolume\":16.70") != std::string::npos);   // metadata = ảnh chụp 18 cuối
  }
  CHECK_EQ(poller::gapFillTxnCount(), (uint32_t)1);
  CHECK(fake::logCount("giao dich bi xoa") >= 1);

  // Lần 2: bơm thật, không script — đi qua đường bình thường, không bị ảnh hưởng bởi lần 1.
  sale(1, 11800);   // 11,80 L x 50.000đ = 590.000đ
  run(2000);

  auto all = txPosts();
  CHECK_EQ(all.size(), (size_t)2);
  if (all.size() == 2) {
    CHECK_EQ(fake::jsonField(all[1].body, "amount"), std::string("590000"));
    CHECK_EQ(fake::jsonField(all[1].body, "volume"), std::string("11.80"));
    CHECK(fake::jsonField(all[1].body, "gapFill").empty());   // giao dịch thường, không có cờ gapFill
  }
  CHECK_EQ(reconNotOk(), (size_t)0);   // đã bù đúng -> cửa sổ không còn lệch gì thêm
}

// ==================================================================== 3b. ngưỡng làm tròn (Review v0.8 mục 1)
// Màn hình trụ làm tròn 0,01 L nhưng đồng hồ tổng đo theo mL -> đồng hồ luôn chạy nhỉnh hơn tổng hiển thị vài mL.
// Dữ liệu thật (2026-12-19/20): 2 giao dịch 67,98 + 26,47 L hiển thị = 94,45 L nhưng đồng hồ tổng 94,466 L (lệch
// 16 mL); 1 giao dịch 137,06 L hiển thị nhưng đồng hồ tổng 137,061 L (lệch 1 mL). Dùng hiddenSale() để đồng hồ
// tổng chạy nhỉnh hơn displayVolMl ĐÚNG NHƯ VẬY ngay trong lúc bơm (giống cách đồng hồ tổng thật ghi chi tiết hơn
// màn hình) — KHÔNG dùng sale() có sẵn vì nó cố tình cho đồng hồ tổng khớp tuyệt đối với số hiển thị.
static void saleWithRoundingNoise(uint8_t addr, uint32_t displayVolMl, uint32_t noiseMl) {
  fake::pump(addr).start();
  run(1500);
  fake::pump(addr).finishWith(displayVolMl);
  fake::pump(addr).hiddenSale(noiseMl);   // đồng hồ tổng chạy thêm noiseMl mà màn hình không hiện (làm tròn)
  run(1500);
}

// Với đúng 2 giao dịch này, reconTolerance() CÓ SẴN (RECON_TOL_BASE_ML=30 + RECON_TOL_PER_SALE_ML=5 x 2 = 40 mL)
// đã đủ lớn hơn 16 mL -> reconcile() tự ra Ok, gapCheckNow() không chạm nhánh Missing/DowntimeGap nào cả, log
// "trong nguong lam tron" (withinRoundingBudget) KHÔNG in ra lần nào. Giữ test này làm bằng chứng SỐNG rằng với
// đúng dữ liệu thật đã cho, không có giao dịch bù — còn test kế tiếp (rounding_noise_breaches_old_tolerance...)
// mới là test chứng minh NGƯỠNG MỚI (RECON_ROUNDING_ML_PER_SALE=20) thật sự cần thiết: nó dùng ĐÚNG tỷ lệ nhiễu
// 8 mL/giao dịch suy ra từ 16 mL / 2 giao dịch ở đây, nhưng lặp đủ nhiều giao dịch để VƯỢT dung sai đối soát cũ
// (chỉ +5 mL/giao dịch) — khi đó nếu không có withinRoundingBudget(), gapCheckNow() đã bù giả.
TEST(replay_real_rounding_noise_94450_vs_94466_no_gap_fill) {
  freshCard();
  boot();
  run(3000);                                       // mở cửa sổ (lấy mốc) lúc rảnh
  saleWithRoundingNoise(1, 67980, 8);               // 67,98 L hiển thị, đồng hồ tổng +8 mL do làm tròn
  saleWithRoundingNoise(1, 26470, 8);               // 26,47 L hiển thị, đồng hồ tổng +8 mL nữa -> cộng dồn 16 mL
  run(2000);
  CHECK_EQ(poller::gapFillTxnCount(), (uint32_t)0);
  for (auto& tx : txPosts()) CHECK(fake::jsonField(tx.body, "gapFill").empty());   // không giao dịch bù nào
  run(RECON_INTERVAL_MS + 5000);                   // cả lịch đóng cửa sổ định kỳ cũng không bù/báo lệch
  CHECK_EQ(poller::gapFillTxnCount(), (uint32_t)0);
  CHECK_EQ(reconNotOk(), (size_t)0);               // 16 mL vẫn trong RECON_TOL_* sẵn có -> cửa sổ đóng OK bình thường
}

TEST(replay_real_rounding_noise_13706_vs_137061_no_gap_fill) {
  freshCard();
  boot();
  run(3000);
  saleWithRoundingNoise(1, 137060, 1);              // 137,06 L hiển thị, đồng hồ tổng +1 mL -> 137,061 L
  run(2000);
  CHECK_EQ(poller::gapFillTxnCount(), (uint32_t)0);
  for (auto& tx : txPosts()) CHECK(fake::jsonField(tx.body, "gapFill").empty());
  run(RECON_INTERVAL_MS + 5000);
  CHECK_EQ(poller::gapFillTxnCount(), (uint32_t)0);
  CHECK_EQ(reconNotOk(), (size_t)0);
}

// Chứng minh ngưỡng MỚI (RECON_ROUNDING_ML_PER_SALE=20) thật sự làm việc, không phải chỉ trùng với dung sai cũ:
// 12 giao dịch x 8 mL nhiễu (đúng tỷ lệ 16 mL/2 giao dịch đo được thật) = 96 mL. Dung sai đối soát CŨ cho cửa sổ
// này chỉ 30 + 5x12 = 90 mL < 96 -> nếu KHÔNG có withinRoundingBudget(), gapCheckNow() đã coi là Missing và bù
// giả ngay lần x2 cuối. Ngưỡng MỚI 20x12 = 240 mL >> 96 -> vẫn đúng là nhiễu làm tròn, không bù.
TEST(rounding_noise_breaches_old_recon_tolerance_but_not_new_rounding_budget) {
  freshCard();
  boot();
  run(3000);
  for (int i = 0; i < 12; i++) saleWithRoundingNoise(1, 5000, 8);   // 5,00 L/lần, +8 mL nhiễu mỗi lần
  run(2000);
  CHECK(fake::logCount("trong nguong lam tron") >= 1);   // withinRoundingBudget() thật sự chặn ít nhất 1 lần
  CHECK_EQ(poller::gapFillTxnCount(), (uint32_t)0);
  for (auto& tx : txPosts()) CHECK(fake::jsonField(tx.body, "gapFill").empty());
}

// Review v0.8.0 bổ sung (2026-12-21): withinRoundingBudget() đổi từ 20×sales sang 20×(sales+1) — lý do: sales=0
// (CHƯA chốt được giao dịch nào trong cửa sổ — đúng tình huống bài 3: gặp ';' trước khi đọc được số nào) cho
// ngưỡng CŨ = 0, nên về mặt CÔNG THỨC chỉ cần >0 mL là đủ bù giả. Test này giống hệt khung của bài 3
// (`replay_capture_20261219_double_sale_with_wiped_first_txn`) — CÙNG kịch bản mất mã do ';' — nhưng đồng hồ
// tổng chỉ lệch 5 mL (nhiễu làm tròn) thay vì 16.705 mL (lượng bị lỡ thật của bài 3): phải KHÔNG bù.
// **Lưu ý trung thực:** ở đúng 5 mL này, `reconTolerance()` CÓ SẴN (RECON_TOL_BASE_ML=30, áp dụng bất kể sales)
// đã đủ lớn hơn 5 mL nên `reconcile()` tự ra `Ok` — KHÔNG chạm nhánh Missing/DowntimeGap, không gọi tới
// `withinRoundingBudget()`. Vì RECON_TOL_BASE_ML(30) > RECON_ROUNDING_ML_PER_SALE(20), ở sales=0 không có giá
// trị diffMl nào vừa VƯỢT dung sai đối soát (>30, để tới được nhánh bù) vừa NẰM TRONG ngưỡng bù mới (<=20) — nên
// với hằng số hiện tại, phần "+1" KHÔNG đổi hành vi quan sát được ở sales=0; nó là sửa cho ĐÚNG VỀ CÔNG THỨC
// (không phụ thuộc ngầm vào RECON_TOL_BASE_ML vẫn luôn lớn hơn RECON_ROUNDING_ML_PER_SALE) — phòng khi
// RECON_TOL_BASE_ML bị giảm vì lý do khác (biên bản đối soát) trong tương lai. Giữ test này để xác nhận ĐÚNG như
// yêu cầu "sales=0, diff nhỏ -> 0 bù", dù không chứng minh được nhánh withinRoundingBudget() có chạy ở đây.
TEST(wiped_txn_before_any_sale_tiny_rounding_noise_no_gap_fill) {
  freshCard();
  fake::pump(1).price = 50000;
  fake::sdWriteFile("/SEQ/P01A.TXT", recordLine(0, 1, 100000));   // cửa sổ đã mở, mốc 100.000 mL, chưa giao dịch nào
  fake::pump(1).totalMl = 100000 + 5;                              // chỉ 5 mL nhiễu làm tròn, KHÔNG phải lượng bị lỡ thật
  fake::pump(1).script['3'].push_back(rawTxn(835000, 1670, "18"));   // ảnh chụp "đang bơm" cuối (giống bài 3)
  fake::pump(1).script['3'].push_back(wipedTxn("12"));                // rồi bị xoá (';') trước khi đọc được số
  boot();
  run(3000);
  CHECK(fake::logCount("giao dich bi xoa") >= 1);        // vẫn phát hiện đúng là bị xoá
  CHECK_EQ(poller::gapFillTxnCount(), (uint32_t)0);       // 5 mL không bù (dù qua reconTolerance() hay qua budget)
  for (auto& tx : txPosts()) CHECK(fake::jsonField(tx.body, "gapFill").empty());
}

// Kịch bản khác (CLAUDE.md §14 mục 12, đề bài "master tắt, trụ bơm 10 L, master bật lại"): trụ KHÔNG còn hiển
// thị gì khi master bật lại (mặc định model = rảnh, tiền 0) — không có giao dịch nào để GapCheck "immediate"
// bám theo, nên phải nhờ lịch đóng cửa sổ ĐỊNH KỲ (reconDue, đã lùi lịch sẵn từ lúc cửa sổ được khôi phục mở)
// phát hiện DOWNTIME_GAP rồi tự bù — đường "boot" trong commitGapFill(), không có last18 nên không có metadata.
TEST(reboot_with_no_displayed_sale_still_recovers_gap_via_scheduled_close) {
  freshCard();
  fake::sdWriteFile("/SEQ/P01A.TXT", recordLine(0, 1, 100000));   // cửa sổ đã mở, mốc 100.000 mL, 0 giao dịch
  fake::pump(1).totalMl = 100000 + 10000;   // trụ đã bơm 10 L trong lúc MASTER tắt, màn hình không còn hiện gì
  fake::pump(1).price = 50000;              // đọc được lúc boot, dùng làm giá cho giao dịch bù (không có last18)
  boot();
  CHECK(fake::logCount("tru 01: khoi phuc cua so doi soat") == 1);
  run(1000);   // reconAt đã lùi lịch ở begin() -> lần rảnh ĐẦU TIÊN (vài trăm ms) đã đủ điều kiện đóng cửa sổ
  CHECK(fake::logCount("BU(boot)") >= 1);
  auto tx = txPosts();
  size_t gapTxCount = 0, gapAmount = 0;
  for (auto& p : tx) if (fake::jsonField(p.body, "gapFill") == "true") {
    gapTxCount++;
    gapAmount = (size_t)atol(fake::jsonField(p.body, "amount").c_str());
    CHECK_EQ(fake::jsonField(p.body, "gapReason"), std::string("boot"));
    CHECK(p.body.find("gapMeta") == std::string::npos);   // không có ảnh chụp "đang bơm" -> không có metadata
  }
  CHECK_EQ(gapTxCount, (size_t)1);
  CHECK_EQ(gapAmount, (size_t)500000);   // 10 L x 50.000đ
  CHECK_EQ(poller::gapFillTxnCount(), (uint32_t)1);
}

// Review v0.8.0 bổ sung: cùng khung "boot" ở trên (sales=0, cửa sổ khôi phục từ SD) nhưng đồng hồ tổng chỉ lệch
// 5 mL (nhiễu làm tròn) thay vì 10 L thật — không được bù. Cùng lưu ý trung thực như test ở trên
// (`wiped_txn_before_any_sale_tiny_rounding_noise_no_gap_fill`): ở 5 mL, `reconTolerance()` CÓ SẴN
// (RECON_TOL_BASE_ML=30) đã chặn trước khi tới `withinRoundingBudget()` — phần "+1" là sửa đúng công thức
// (không phụ thuộc ngầm RECON_TOL_BASE_ML > RECON_ROUNDING_ML_PER_SALE), không phải thứ đang chặn Ở ĐÂY.
TEST(reboot_with_tiny_rounding_noise_at_zero_sales_no_gap_fill) {
  freshCard();
  fake::sdWriteFile("/SEQ/P01A.TXT", recordLine(0, 1, 100000));
  fake::pump(1).totalMl = 100000 + 5;   // chỉ 5 mL, không phải lượng bị lỡ thật
  fake::pump(1).price = 50000;
  boot();
  CHECK(fake::logCount("tru 01: khoi phuc cua so doi soat") == 1);
  run(1000);
  CHECK(fake::logCount("BU(boot)") == 0);
  CHECK_EQ(poller::gapFillTxnCount(), (uint32_t)0);
  for (auto& tx : txPosts()) CHECK(fake::jsonField(tx.body, "gapFill").empty());
}

// ==================================================================== 5. mất mạng
TEST(network_down_scanning_continues_queue_drains_later) {
  freshCard();
  fake::server().up = false;
  boot();
  run(2000);
  g_maxBusGap = 0;
  for (uint32_t i = 0; i < 6; i++) sale((uint8_t)(i % 2 + 1), 1000 * (i + 1));
  run(3000);
  CHECK_EQ(fake::sdList("/Q").size(), (size_t)6);  // đủ 6 giao dịch trên SD
  CHECK_EQ(txPosts().size(), (size_t)0);
  // Quét chỉ bị chặn đúng một lần connect() (W5500 chặn tới UPLOAD_CONNECT_TIMEOUT_MS), không lâu hơn.
  CHECK(g_maxBusGap <= UPLOAD_CONNECT_TIMEOUT_MS + POLL_ROUND_MS + 20);
  fake::server().up = true;
  run(UPLOAD_BACKOFF_MAX_MS + 20000);
  CHECK_EQ(fake::server().storedTx.size(), (size_t)6);
  CHECK_EQ(txPosts().size(), (size_t)6);           // không gửi trùng
  CHECK_EQ(fake::sdList("/Q").size(), (size_t)0);
}

// ==================================================================== 6. đóng cưỡng bức
TEST(busy_pump_forces_close_and_carries_in_progress_volume) {
  freshCard();
  boot();
  run(3000);
  PumpRecord before = record(1);
  CHECK(before.win.open);
  uint32_t t0 = fake::pump(1).totalMl;             // đồng hồ tổng trước lần bơm dài (lệnh 7 trả thẳng mL)
  fake::pump(1).rateMlPerS = 1;                    // bơm rất chậm: trụ bận liên tục > 30 phút
  fake::pump(1).start();
  run(RECON_INTERVAL_MS + RECON_MAX_EXTENSION_MS + 10000);
  CHECK(fake::pump(1).active);
  PumpRecord forced = record(1);
  CHECK_EQ(forced.win.index, before.win.index + 1);   // cửa sổ cũ đã đóng dù trụ chưa rảnh
  CHECK(forced.win.forcedOpen);
  CHECK(forced.win.startTotal + 1 >= t0 && forced.win.startTotal <= t0 + 1);   // phần đang bơm bị trừ khỏi mốc
  CHECK_EQ(reconNotOk(), (size_t)0);
  fake::pump(1).finish();                          // ~1,8 L, cả phần trước lúc đóng cưỡng bức
  run(RECON_INTERVAL_MS + 10000);
  CHECK_EQ(record(1).win.index, before.win.index + 2);   // cửa sổ mang phần đang bơm cũng đã đóng ...
  CHECK_EQ(reconNotOk(), (size_t)0);               // ... và KHỚP: lượng đang bơm được tính cho cửa sổ sau
  CHECK_EQ(fake::server().storedTx.size(), (size_t)1);
}

// ==================================================================== thêm: §12.2 + trụ chết
TEST(unsettled_reading_commits_settled_amount) {
  freshCard();
  boot();
  run(2000);
  fake::pump(1).start();
  run(1500);
  fake::pump(1).finishWith(1000);                  // 20.000 đ
  // Số chưa chốt (19.980 đ thay vì 20.000): addr "1" + tien 08991::: (đảo, 19980) + lit 999::::: (đảo, 9,99L) + trạng thái "02".
  fake::pump(1).script['3'].push_back(std::string("1") + "08991:::" + "999:::::" + "02");
  run(5000);
  auto tx = txPosts();
  CHECK_EQ(tx.size(), (size_t)1);
  if (!tx.empty()) CHECK_EQ(fake::jsonField(tx[0].body, "amount"), std::string("20000"));
  CHECK_EQ(fake::logCount("chot khong kip"), 0);
}

TEST(dead_pump_does_not_block_others) {
  freshCard();
  fake::pump(2).present = false;                   // trụ 2 không trả lời (timeout mỗi lần hỏi)
  boot();
  run(2000);
  sale(1, 1000);
  run(5000);
  CHECK_EQ(fake::server().storedTx.size(), (size_t)1);
  CHECK(fake::logCount("tru 02: khong tra loi") >= 1);
  CHECK_EQ(poller::onlineCount(), (uint8_t)1);
}

// ------------------------------------------------------------------ runner
static int runOne(const char* name) {
  for (int i = 0; i < g_count; i++) {
    if (strcmp(g_tests[i].name, name) != 0) continue;
    g_test = g_tests[i].name;
    fake::echoLog = getenv("SEENGATE_IT_VERBOSE") != nullptr;
    g_tests[i].fn();
    if (g_fail) { printf("  log cuoi:\n"); fake::dumpLog(25); }
    std::error_code ec;
    if (!g_root.empty() && g_fail == 0) fs::remove_all(g_root, ec);
    printf("%s %s (%d checks)\n", g_fail ? "FAIL" : "PASS", g_test, g_pass + g_fail);
    return g_fail ? 1 : 0;
  }
  printf("khong co test %s\n", name);
  return 2;
}

int main(int argc, char** argv) {
  setvbuf(stdout, nullptr, _IONBF, 0);
  if (argc > 1) return runOne(argv[1]);
  // Mỗi test một tiến trình: biến toàn cục của poller/uploader/txqueue bắt đầu sạch.
  std::string self = argv[0];
  if (self.find(' ') != std::string::npos) self = "\"" + self + "\"";
  int failed = 0;
  for (int i = 0; i < g_count; i++) {
    std::string cmd = self + " " + g_tests[i].name;
    if (system(cmd.c_str()) != 0) failed++;
  }
  printf("\n%d integration tests, %d passed, %d failed\n", g_count, g_count - failed, failed);
  return failed ? 1 : 0;
}
