// Unit test logic THUẦN của firmware SEENGATE, chạy trên máy tính (không cần Arduino):
//   bash firmware/test/run_tests.sh
// Biên dịch cùng các file nguồn thật của firmware (pump_protocol, fw_logic, clock_time) — không có bản sao logic.
// Giá trị kỳ vọng (giây từ 2000, giá suy ra...) tính độc lập bằng Python, KHÔNG lấy từ chính code được test.
#include <stdio.h>
#include <string.h>

#include "pump_protocol.h"
#include "fw_logic.h"
#include "clock_time.h"

static int g_pass = 0, g_fail = 0;
static const char* g_test = "";

#define CHECK(cond) do { if (cond) g_pass++; else { g_fail++; \
  printf("  FAIL [%s] %s:%d  %s\n", g_test, __FILE__, __LINE__, #cond); } } while (0)
#define CHECK_EQ(a, b) do { auto _a = (a); auto _b = (b); if (_a == _b) g_pass++; else { g_fail++; \
  printf("  FAIL [%s] %s:%d  %s == %s  (got %ld, want %ld)\n", g_test, __FILE__, __LINE__, #a, #b, \
              (long)_a, (long)_b); } } while (0)
#define CHECK_STR(a, b) do { const char* _a = (a); const char* _b = (b); if (strcmp(_a, _b) == 0) g_pass++; \
  else { g_fail++; printf("  FAIL [%s] %s:%d\n      got  \"%s\"\n      want \"%s\"\n", g_test, __FILE__, \
              __LINE__, _a, _b); } } while (0)
#define TEST(name) static void name(); static struct name##_reg { name##_reg() { register_test(#name, name); } } name##_inst; static void name()

typedef void (*TestFn)();
static struct { const char* name; TestFn fn; } g_tests[128];
static int g_count = 0;
static void register_test(const char* name, TestFn fn) { g_tests[g_count].name = name; g_tests[g_count].fn = fn; g_count++; }

// ---------- helpers ----------
// payload lệnh 3 THẬT (bắt gói 2026-12-19, CLAUDE.md §14), ĐÃ bỏ địa chỉ (PumpBus tự bỏ, xem rs485_pump.h):
//   tien[8] lit[8] trangThai[2]   — tien/lit đảo ngược (hàng đơn vị trước), ':' = vị trí trống.
// KHÔNG còn dauCham/thoiGian như giả thuyết cũ (source 2022 Slave_ESP — giao thức đó không chạy qua RS485).
static void encode8(uint32_t value, char* out) {   // nghịch đảo của decode8() trong pump_protocol.cpp
  for (uint8_t i = 0; i < 8; i++) { out[i] = value == 0 ? ':' : (char)('0' + value % 10); if (value) value /= 10; }
}
static char g_payload[32];
static const char* txnPayload(uint32_t amount, uint32_t vol, const char* status2, const char* extra = "") {
  char a[9], v[9];
  encode8(amount, a); a[8] = 0;
  encode8(vol, v); v[8] = 0;
  snprintf(g_payload, sizeof g_payload, "%s%s%s%s", a, v, status2, extra);
  return g_payload;
}
// Chuỗi 8 ký tự thô (không qua encode8) — để test decode8 từ chối ký tự lạ (vd ';' khi trụ xoá giao dịch giữa chừng).
static const char* txnPayloadRaw(const char* amount8, const char* volume8, const char* status2) {
  snprintf(g_payload, sizeof g_payload, "%s%s%s", amount8, volume8, status2);
  return g_payload;
}

static bool parse(const char* p, PumpTxn& t) { return parseTxn(p, (uint8_t)strlen(p), t); }

static PumpTxn txn(uint32_t amount, bool done, uint32_t vol = 581) {
  PumpTxn t{};
  parse(txnPayload(amount, vol, done ? "02" : "08"), t);
  return t;
}

static FrameReader::Feed feedAll(FrameReader& r, const char* bytes) {
  FrameReader::Feed last = FrameReader::Feed::More;
  for (; *bytes; bytes++) {
    last = r.feed(*bytes);
    if (last != FrameReader::Feed::More) break;
  }
  return last;
}

// =====================================================================
// 1. Khung RS485 + parser
// =====================================================================
TEST(frame_valid_and_garbage_around) {
  FrameReader r; r.reset();
  CHECK(feedAll(r, "xx\r\n<1" "0012000:" "0000558:" "08>") == FrameReader::Feed::Frame);
  CHECK_STR(r.data(), "1" "0012000:" "0000558:" "08");
  CHECK_EQ(r.length(), 19);   // addr[1] + tien[8] + lit[8] + trangThai[2]
}

TEST(frame_restart_on_second_open_bracket) {
  FrameReader r; r.reset();
  CHECK(feedAll(r, "<013<21500>") == FrameReader::Feed::Frame);
  CHECK_STR(r.data(), "21500");   // phần trước '<' thứ hai bị bỏ
}

TEST(frame_without_close_is_never_complete) {
  FrameReader r; r.reset();
  CHECK(feedAll(r, "<00120000") == FrameReader::Feed::More);
}

TEST(frame_overflow_reports_and_recovers) {
  FrameReader r; r.reset();
  char longFrame[PUMP_FRAME_MAX + 13];
  memset(longFrame, '7', sizeof longFrame);
  longFrame[0] = '<';
  longFrame[sizeof longFrame - 2] = '>';
  longFrame[sizeof longFrame - 1] = 0;
  CHECK(feedAll(r, longFrame) == FrameReader::Feed::Overflow);
  CHECK_EQ(strlen(r.data()), (size_t)PUMP_FRAME_MAX);   // vẫn kết thúc 0, không tràn
  r.reset();
  CHECK(feedAll(r, "<21500>") == FrameReader::Feed::Frame);  // khung sau vẫn đọc được
  CHECK_STR(r.data(), "21500");
}

TEST(frame_empty) {
  FrameReader r; r.reset();
  CHECK(feedAll(r, "<>") == FrameReader::Feed::Frame);
  CHECK_EQ(r.length(), 0);
  PumpTxn t{};
  CHECK(!parseTxn(r.data(), r.length(), t));
}

TEST(parse_txn_fields) {
  // Đối chiếu trực tiếp với gói thật bắt được 2026-12-19 (CLAUDE.md §14 mục 3): <15613161:8976::::20>, bỏ addr
  // '1' còn "5613161:8976::::20" -> tiền 1.613.165đ, 67,98 L, trạng thái "20" (chưa xong, đang hiện lại số cũ).
  PumpTxn t{};
  CHECK(parse(txnPayloadRaw("5613161:", "8976::::", "20"), t));
  CHECK_EQ(t.amount, 1613165u);
  CHECK_EQ(t.volumeRaw, 6798u);
  CHECK_EQ(t.decimals, 2);
  CHECK_STR(t.status, "20");
  CHECK(!t.done);   // status[1] = '0' = nghỉ, không phải '2'

  // <1331826::7462::::12> -> 628.133đ, 26,47 L, status "12" -> status[1]='2' -> CHỐT.
  CHECK(parse(txnPayloadRaw("331826::", "7462::::", "12"), t));
  CHECK_EQ(t.amount, 628133u);
  CHECK_EQ(t.volumeRaw, 2647u);
  CHECK(t.done);

  // value = 0 -> cả 8 ký tự ':' ("màn hình vừa xoá về 0").
  CHECK(parse(txnPayload(0, 0, "20"), t));
  CHECK_EQ(t.amount, 0u);
  CHECK(!t.done);

  CHECK(parse(txnPayload(99999999, 99999999, "02"), t));
  CHECK_EQ(t.amount, 99999999u);
  CHECK_EQ(t.volumeRaw, 99999999u);
  CHECK(t.done);
}

TEST(parse_txn_rejects_bad_frames) {
  PumpTxn t{};
  char ok[32];
  strcpy(ok, txnPayload(120000, 5581, "08"));
  CHECK(!parseTxn(ok, 17, t));                                                  // thiếu 1 ký tự
  CHECK(!parse("", t));
  CHECK(!parse(txnPayloadRaw("0012O00:", "0000558:", "08"), t));                // chữ O thay số 0
  CHECK(!parse(txnPayloadRaw("0012000:", "000055 :", "08"), t));                // khoảng trắng
  CHECK(!parse(txnPayloadRaw("0012000:", "0000558:", "x8"), t));                // status[0] không phải số
  CHECK(!parse(txnPayloadRaw("0012000:", "0000558:", "8x"), t));                // status[1] không phải số
  // ';' (trụ xoá giao dịch giữa chừng, §14 mục 5c/5e) -> "không có số hợp lệ", KHÔNG suy ra số từ khung đó.
  CHECK(!parse(txnPayloadRaw(";;;;;;;;", ";;;;;;;;", "12"), t));
  CHECK(parse(txnPayload(120000, 5581, "08", "EXTRA"), t));   // dài hơn: phần thừa bị bỏ qua (PUMP_FRAME_MAX giới hạn ở tầng FrameReader)
}

TEST(parse_price) {
  uint32_t p = 0;
  CHECK(parsePrice("21500", 5, p)); CHECK_EQ(p, 21500u);
  CHECK(!parsePrice("00000", 5, p));   // giá 0 = không hợp lệ
  CHECK(!parsePrice("2150", 4, p));
  CHECK(!parsePrice("21a00", 5, p));
  CHECK(!parsePrice("", 0, p));
}

TEST(address_format) {
  // [Verified §14]: PUMP_ADDR_WIDTH mặc định 1 (không đệm 0); addr >= 10 vẫn phải ra 2 chữ số (đối xứng với
  // chiều hỏi, vì cách đánh địa chỉ >= 10 của trụ thật vẫn là [Unknown] — formatAddr tự chuyển, xem pump_protocol.h).
  char out[3] = {0};
  CHECK_EQ(formatAddr(1, out), 1); out[1] = 0; CHECK_STR(out, "1");
  CHECK_EQ(formatAddr(9, out), 1); out[1] = 0; CHECK_STR(out, "9");
  CHECK_EQ(formatAddr(16, out), 2); out[2] = 0; CHECK_STR(out, "16");
}

TEST(fingerprint_ignores_status_but_not_sale_fields) {
  PumpTxn active = txn(120000, false), done = txn(120000, true);
  CHECK_EQ(active.fp, done.fp);                                // cùng lần bơm, chỉ khác trạng thái
  CHECK(txn(120001, true).fp != done.fp);                      // khác tiền
  CHECK(txn(120000, true, 582).fp != done.fp);                 // khác lít
  // Khung thật KHÔNG có trường giờ (khác giả thuyết cũ theo source 2022) -> 2 lần đọc CÙNG tiền+lít luôn cùng
  // fp dù khác thời điểm. evaluateReading() chỉ cần phân biệt "giống lần chốt trước" lúc boot, không cần khoá
  // chống trùng trong một phiên chạy liên tục (đã có trạng thái ACTIVE/DONE lo việc đó).
}

// =====================================================================
// 2. Phát hiện giao dịch hoàn tất
// =====================================================================
TEST(commit_only_on_active_to_done) {
  uint8_t st = PUMP_ST_UNKNOWN;
  CHECK(!evaluateReading(st, true, 0, txn(7000, false)));    // boot, đang bơm
  CHECK(!evaluateReading(st, true, 0, txn(50000, false)));
  CHECK(evaluateReading(st, true, 0, txn(120000, true)));    // đang bơm -> xong: CHỐT
  CHECK(!evaluateReading(st, true, 0, txn(120000, true)));   // vẫn xong: không chốt lại
  CHECK(!evaluateReading(st, true, 0, txn(120000, true)));
  CHECK(!evaluateReading(st, true, 0, txn(0, false)));       // lần bơm mới bắt đầu
  CHECK(evaluateReading(st, true, 0, txn(30000, true)));   // lần 2: CHỐT
}

TEST(no_recommit_after_reboot_same_fingerprint) {
  PumpTxn last = txn(120000, true);
  uint8_t st = PUMP_ST_UNKNOWN;                               // vừa reboot
  CHECK(!evaluateReading(st, true, last.fp, last));
  CHECK_EQ(st, PUMP_ST_DONE);
  CHECK(!evaluateReading(st, true, last.fp, last));
}

TEST(commit_after_reboot_when_sale_finished_during_reboot) {
  PumpTxn previous = txn(120000, true), finishedWhileDown = txn(80000, true);
  uint8_t st = PUMP_ST_UNKNOWN;
  CHECK(evaluateReading(st, true, previous.fp, finishedWhileDown));
}

TEST(first_install_commits_displayed_sale_once) {
  uint8_t st = PUMP_ST_UNKNOWN;
  CHECK(evaluateReading(st, false, 0, txn(120000, true)));
  CHECK(!evaluateReading(st, false, 0, txn(120000, true)));
}

TEST(zero_amount_never_commits) {
  uint8_t st = PUMP_ST_ACTIVE;
  CHECK(!evaluateReading(st, true, 0, txn(0, true)));         // nhấc cò rồi gác, không bơm
  st = PUMP_ST_UNKNOWN;
  CHECK(!evaluateReading(st, false, 0, txn(0, true)));
}

TEST(reboot_mid_pumping_then_done_commits) {
  uint8_t st = PUMP_ST_UNKNOWN;
  CHECK(!evaluateReading(st, true, 123, txn(40000, false)));
  CHECK(evaluateReading(st, true, 123, txn(90000, true)));
}

// =====================================================================
// 3. seq / txid
// =====================================================================
TEST(seq_increments_from_record) {
  CHECK_EQ(nextSeq(true, 41, true, 999), 42u);
  CHECK_EQ(nextSeq(true, 41, false, 0), 42u);
}

TEST(seq_seeded_from_rtc_seconds) {
  ClockTime t{};
  CHECK(rtc::parse("2026-12-04 20:30:00", t));
  CHECK_EQ(rtc::secondsSince2000(t), 849731400u);              // Python: (2026-12-04 20:30 - 2000-01-01)
  CHECK_EQ(nextSeq(false, 0, true, rtc::secondsSince2000(t)), 849731400u);
  CHECK_EQ(nextSeq(false, 0, false, 0), 1u);                   // RTC hỏng
}

TEST(seconds_since_2000_known_values) {
  ClockTime t{};
  CHECK(rtc::parse("2024-02-29 23:59:59", t)); CHECK_EQ(rtc::secondsSince2000(t), 762566399u);
  CHECK(rtc::parse("2024-03-01 00:00:00", t)); CHECK_EQ(rtc::secondsSince2000(t), 762566400u);
  CHECK(rtc::parse("2099-12-31 23:59:59", t)); CHECK_EQ(rtc::secondsSince2000(t), 3155759999u);  // vẫn vừa uint32
}

TEST(reseed_after_sd_reset_is_above_previous_seqs) {
  ClockTime t{};
  rtc::parse("2026-12-04 08:00:00", t);
  uint32_t seq = nextSeq(false, 0, true, rtc::secondsSince2000(t));
  for (int i = 0; i < 500; i++) seq = nextSeq(true, seq, true, 0);   // 500 sale trong ngày (<= 1 sale/giây)
  rtc::parse("2026-12-04 20:00:00", t);                               // thẻ bị format lúc 20:00
  CHECK(nextSeq(false, 0, true, rtc::secondsSince2000(t)) > seq);
}

TEST(rtc_parse_rejects_invalid) {
  ClockTime t{};
  CHECK(!rtc::parse("2026-02-30 10:00:00", t));
  CHECK(!rtc::parse("2023-12-04 10:00:00", t));   // trước 2024 = RTC chưa đặt giờ
  CHECK(!rtc::parse("2026-12-04 24:00:00", t));
  CHECK(!rtc::parse("2026-12-04", t));
  CHECK(!rtc::parse("hello", t));
  CHECK(rtc::parse("2028-02-29 00:00:00", t));    // năm nhuận
  char iso[32];
  rtc::parse("2026-12-04 20:30:05", t);
  rtc::formatIso(t, iso, sizeof iso);
  CHECK_STR(iso, "2026-12-04T20:30:05+07:00");
}

TEST(txid_format_and_uniqueness) {
  char a[40], b[40];
  CHECK_EQ(formatTxId(a, sizeof a, "ST01", 1, 123), 11);
  CHECK_STR(a, "ST01-01-123");
  formatTxId(b, sizeof b, "ST01", 1, 123); CHECK_STR(a, b);          // cùng input -> cùng txid
  formatTxId(b, sizeof b, "ST01", 1, 124); CHECK(strcmp(a, b) != 0);
  formatTxId(b, sizeof b, "ST01", 2, 123); CHECK(strcmp(a, b) != 0);
  formatTxId(b, sizeof b, "ST02", 1, 123); CHECK(strcmp(a, b) != 0);
  // Không thể đụng nhau qua dấu '-': stationCode cấm '-' (config.cpp), dispenser luôn 2 số
  int n = formatTxId(a, sizeof a, "ABCDEFGHIJKLMNOP", 16, 4294967295u);
  CHECK_STR(a, "ABCDEFGHIJKLMNOP-16-4294967295");
  CHECK(n > 0 && n < 40);
}

// =====================================================================
// 4. Chuẩn hoá
// =====================================================================
TEST(fuel_name_sanitized) {
  char s1[] = "X\xE1ng E5";            sanitizeFuelName(s1); CHECK_STR(s1, "X?ng E5");
  char s2[] = "X\xC4\x83ng";           sanitizeFuelName(s2); CHECK_STR(s2, "X??ng");   // UTF-8 2 byte -> 2 '?'
  char s3[] = "DO \"0,05\" \\S";       sanitizeFuelName(s3); CHECK_STR(s3, "DO  0,05   S");
  char s4[] = "RON\t95\x7F";           sanitizeFuelName(s4); CHECK_STR(s4, "RON?95?");
  char s5[] = "";                      sanitizeFuelName(s5); CHECK_STR(s5, "");
  char s6[] = "RON 95-III";            sanitizeFuelName(s6); CHECK_STR(s6, "RON 95-III");
}

TEST(volume_rounding) {
  uint32_t v; uint8_t d;
  roundVolume(60455, 4, v, d); CHECK_EQ(v, 6046u); CHECK_EQ(d, 3);     // 6.0455 -> 6.046 (nửa lên)
  roundVolume(60454, 4, v, d); CHECK_EQ(v, 6045u);
  roundVolume(5581, 3, v, d);  CHECK_EQ(v, 5581u); CHECK_EQ(d, 3);     // đã 3 số lẻ: giữ nguyên
  roundVolume(6, 0, v, d);     CHECK_EQ(v, 6u);    CHECK_EQ(d, 0);
  roundVolume(99999999, 4, v, d); CHECK_EQ(v, 10000000u);              // 9999.9999 -> 10000.000, không tràn
  char s[16];
  formatScaled(6046, 3, s, sizeof s); CHECK_STR(s, "6.046");
  formatScaled(5, 3, s, sizeof s);    CHECK_STR(s, "0.005");
  formatScaled(0, 3, s, sizeof s);    CHECK_STR(s, "0.000");
  formatScaled(6, 0, s, sizeof s);    CHECK_STR(s, "6");
  formatScaled(10000000, 3, s, sizeof s); CHECK_STR(s, "10000.000");
}

TEST(derive_price) {
  CHECK_EQ(derivePrice(txn(120000, true, 600)), 20000u);   // 120.000đ / 6,00 L = 20.000đ/L
  CHECK_EQ(derivePrice(txn(0, true, 0)), 0u);              // lít 0 -> 0, không chia cho 0
  PumpTxn t = txn(20120, true, 100);                        // 20.120đ / 1,00 L
  CHECK_EQ(derivePrice(t), 20120u);
}

TEST(derive_price_overflow_is_not_garbage) {
  // Khung hỏng/khác thường: 99.999.999 đ cho 0,01 L -> 999.999.990.000 không vừa uint32.
  PumpTxn t{};
  CHECK(parse(txnPayload(99999999, 1, "12"), t));
  uint32_t p = derivePrice(t);
  CHECK(p == 0);   // 0 = "không xác định", KHÔNG được là một số bị cắt bớt bit gửi lên server
}

// =====================================================================
// 5. JSON + HTTP
// =====================================================================
TEST(json_typical) {
  char out[384];
  size_t n = buildTxnJson(out, sizeof out, "ST99", 1, 412695347, "RON 95-III", 21500, txn(120000, true),
                          "2026-12-04T20:30:00+07:00");
  CHECK_STR(out, "{\"stationId\":\"ST99\",\"dispenser\":\"01\",\"pumpCode\":\"412695347\","
                 "\"deviceTxId\":\"ST99-01-412695347\",\"fuelType\":\"RON 95-III\",\"unitPrice\":21500,"
                 "\"volume\":5.81,\"amount\":120000,\"finishedAt\":\"2026-12-04T20:30:00+07:00\"}");
  CHECK_EQ(n, strlen(out));
}

TEST(json_zero_amount_empty_fuel_no_clock) {
  char out[384];
  PumpTxn t{};
  parse(txnPayload(0, 0, "00"), t);
  CHECK(buildTxnJson(out, sizeof out, "ST99", 2, 7, "", 0, t, nullptr) > 0);
  CHECK_STR(out, "{\"stationId\":\"ST99\",\"dispenser\":\"02\",\"pumpCode\":\"7\",\"deviceTxId\":\"ST99-02-7\","
                 "\"fuelType\":\"\",\"unitPrice\":0,\"volume\":0.00,\"amount\":0,\"finishedAt\":null}");
}

// (Giả thuyết cũ test ở đây là dauCham 0..4 -> số lẻ thay đổi được, cần roundVolume cắt về 3 số lẻ. Khung thật
// luôn CỐ ĐỊNH 2 số lẻ [Verified §14] nên đường này không còn xảy ra với dữ liệu thật; roundVolume()/formatScaled()
// vẫn được test trực tiếp ở "volume_rounding" phía trên — giữ hàm tổng quát để không phải sửa lại JSON builder.)

TEST(json_worst_case_fits_and_overflow_is_safe) {
  char out[384];
  PumpTxn t{};
  parse(txnPayload(99999999, 99999999, "28"), t);
  size_t n = buildTxnJson(out, sizeof out, "ABCDEFGHIJKLMNOP", 16, 4294967295u, "ABCDEFGHIJKLMNOPQRSTUVW",
                          99999, t, "2099-12-31T23:59:59+07:00");
  CHECK(n > 0 && n < sizeof out);
  CHECK_EQ(n, (size_t)252);   // khớp số đo bằng firmware/tools/replay_ingest.sh

  char small[100];
  memset(small, 'Z', sizeof small);
  CHECK_EQ(buildTxnJson(small, 60, "ST99", 1, 1, "RON", 1, t, nullptr), (size_t)0);   // không vừa -> 0
  CHECK(small[59] == 0 && small[60] == 'Z');                                          // không ghi tràn
}

TEST(http_header_format) {
  const char* body = "{\"a\":1}";
  char h[340];
  size_t n = buildRequestHeader(h, sizeof h, "/api/v1/ingest/transaction", "192.168.1.10", 8080, "ST99",
                                "sg_devtestkey_ST99", strlen(body));
  CHECK_STR(h, "POST /api/v1/ingest/transaction HTTP/1.1\r\n"
               "Host: 192.168.1.10:8080\r\n"
               "X-Station-Id: ST99\r\n"
               "X-Api-Key: sg_devtestkey_ST99\r\n"
               "Content-Type: application/json\r\n"
               "Content-Length: 7\r\n"
               "Connection: close\r\n\r\n");
  CHECK_EQ(n, strlen(h));
}

TEST(http_header_content_length_matches_real_body) {
  char body[384], h[340];
  size_t len = buildTxnJson(body, sizeof body, "ST99", 1, 412695347, "RON 95-III", 21500, txn(120000, true),
                            "2026-12-04T20:30:00+07:00");
  buildRequestHeader(h, sizeof h, "/api/v1/ingest/transaction", "relay.example", 80, "ST99", "k", len);
  char expect[40];
  snprintf(expect, sizeof expect, "Content-Length: %u\r\n", (unsigned)len);
  CHECK(strstr(h, expect) != nullptr);
  CHECK_EQ(len, (size_t)206);   // khớp replay_ingest.sh (body=206B) — "5.81" ngắn hơn "5.581" cũ 1 ký tự
}

TEST(http_header_worst_case_and_overflow) {
  char h[340];
  char key[64], host[48];
  memset(key, 'k', 63); key[63] = 0; memcpy(key, "sg_", 3);
  memset(host, 'h', 47); host[47] = 0;
  size_t n = buildRequestHeader(h, sizeof h, "/api/v1/ingest/heartbeat", host, 65535,
                                "ABCDEFGHIJKLMNOP", key, 383);
  CHECK(n > 0 && n < sizeof h);
  CHECK_EQ(buildRequestHeader(h, 50, "/x", "h", 80, "S", "k", 1), (size_t)0);
}

TEST(http_status_parse_and_classify) {
  CHECK_EQ(parseHttpStatus("HTTP/1.1 200 "), 200);            // Tomcat: không có reason phrase
  CHECK_EQ(parseHttpStatus("HTTP/1.1 401 Unauthorized"), 401);
  CHECK_EQ(parseHttpStatus(""), 0);
  CHECK_EQ(parseHttpStatus("garbage"), 0);
  CHECK(classifyHttpStatus(200) == HttpOutcome::Success);
  CHECK(classifyHttpStatus(204) == HttpOutcome::Success);
  CHECK(classifyHttpStatus(401) == HttpOutcome::AuthFailed);
  CHECK(classifyHttpStatus(403) == HttpOutcome::AuthFailed);
  CHECK(classifyHttpStatus(400) == HttpOutcome::Rejected);
  CHECK(classifyHttpStatus(404) == HttpOutcome::Rejected);
  CHECK(classifyHttpStatus(408) == HttpOutcome::Retry);
  CHECK(classifyHttpStatus(429) == HttpOutcome::Retry);
  CHECK(classifyHttpStatus(500) == HttpOutcome::Retry);
  CHECK(classifyHttpStatus(0) == HttpOutcome::Retry);          // lỗi mạng / timeout
}

// =====================================================================
// 6. Đối soát lớp 4: Σ lít đã chốt vs Δ đồng hồ tổng (giá trị kỳ vọng tính bằng Python)
// =====================================================================
static PumpTxn saleMl(uint32_t volRaw, uint8_t decimals) {
  PumpTxn t{};
  t.amount = 100000;
  t.volumeRaw = volRaw;
  t.decimals = decimals;
  t.done = true;
  return t;
}

// Cửa sổ index 7, mốc 123.456,780 L, 2 giao dịch 5,581 L + 6,45 L = 12.031 mL.
// [Verified §14] lệnh 7 trả thẳng mL (TOTAL_DECIMALS = 3) -> mốc viết đủ 3 số lẻ (780, không phải 78 như giả
// thuyết cũ 0,01 L/đơn vị).
static ReconWindow window2Sales(uint32_t fromSec = 0) {
  ReconWindow w{};
  reconOpen(w, 7, 123456780, 0, fromSec, false);
  reconAddSale(w, saleMl(5581, 3));
  reconAddSale(w, saleMl(645, 2));
  return w;
}

TEST(volume_to_ml) {
  CHECK_EQ(volumeToMl(5581, 3), 5581u);
  CHECK_EQ(volumeToMl(645, 2), 6450u);
  CHECK_EQ(volumeToMl(60455, 4), 6046u);   // làm tròn nửa lên
  CHECK_EQ(volumeToMl(7, 0), 7000u);
}

TEST(ml_to_total_units_and_wrap_subtract) {
  // TOTAL_DECIMALS = 3 [Verified §14]: đơn vị tổng CHÍNH LÀ mL -> mlToTotalUnits là phép đồng nhất (không còn
  // làm tròn /10 như giả thuyết cũ TOTAL_DECIMALS=2).
  CHECK_EQ(mlToTotalUnits(5581), 5581u);
  CHECK_EQ(mlToTotalUnits(5585), 5585u);
  CHECK_EQ(totalMinus(100, 30), 70u);
  CHECK_EQ(totalMinus(10, 30), 999999980u);  // quay vòng 10^9 — không phụ thuộc TOTAL_DECIMALS
}

TEST(parse_totalizer_and_counter) {
  uint32_t v = 0;
  CHECK(parseTotalizer("012345678", 9, v));
  CHECK_EQ(v, 12345678u);
  CHECK(parseTotalizer("999999999", 9, v));
  CHECK_EQ(v, 999999999u);
  CHECK(!parseTotalizer("01234567", 8, v));   // thiếu ký tự
  CHECK(!parseTotalizer("0123x5678", 9, v));
  CHECK(parseCounter("000000042", 9, v));
  CHECK_EQ(v, 42u);
}

TEST(recon_ok_within_tolerance) {
  ReconWindow w = window2Sales();
  CHECK_EQ(w.recordedMl, 12031u);
  CHECK_EQ((unsigned)w.sales, 2u);
  ReconResult r = reconcile(w, 123468810, false, 0, false);   // đồng hồ +12,03 L (123.456,780 -> 123.468,810)
  CHECK(r.status == ReconStatus::Ok);
  CHECK_EQ(r.meterMl, 12030u);
  CHECK_EQ(r.diffMl, -1);
  CHECK_EQ(r.counterDelta, -1);
}

TEST(recon_missing_keeps_positive_sign) {   // đồng hồ chạy thêm 2 L không có giao dịch -> THIẾU data
  ReconResult r = reconcile(window2Sales(), 123470810, false, 0, false);
  CHECK(r.status == ReconStatus::Missing);
  CHECK_EQ(r.meterMl, 14030u);
  CHECK_EQ(r.diffMl, 1999);
}

TEST(recon_excess_keeps_negative_sign) {    // ghi nhiều hơn đồng hồ -> DƯ, khác hướng với thiếu
  ReconWindow w{};
  reconOpen(w, 1, 10000, 0, 0, false);
  reconAddSale(w, saleMl(5000, 3));
  ReconResult r = reconcile(w, 10000, false, 0, false);
  CHECK(r.status == ReconStatus::Excess);
  CHECK_EQ(r.diffMl, -5000);
}

TEST(recon_tolerance_and_forced) {
  ReconWindow w = window2Sales();
  CHECK_EQ(reconTolerance(w, false), 40u);                                 // 30 + 2 x 5
  CHECK_EQ(reconTolerance(w, true), 290u);
  uint32_t endPlus39 = 123456780 + 12070;                                  // +12.070 mL -> lệch +39: trong dung sai
  CHECK(reconcile(w, endPlus39, false, 0, false).status == ReconStatus::Ok);
  uint32_t endPlus49 = 123456780 + 12080;                                  // +12.080 mL -> lệch +49 > 40
  CHECK(reconcile(w, endPlus49, false, 0, false).status == ReconStatus::Missing);
  ReconResult forced = reconcile(w, endPlus49, false, 0, true);            // đóng cưỡng bức: dung sai 290
  CHECK(forced.status == ReconStatus::Ok);
  CHECK(forced.forced);
  w.forcedOpen = true;                                                     // mở cưỡng bức cũng nới dung sai
  CHECK_EQ(reconTolerance(w, false), 290u);
}

TEST(recon_downtime_gap_after_reboot) {
  ReconWindow w = window2Sales();
  w.afterReboot = true;                                                    // khôi phục từ SD lúc boot
  ReconResult r = reconcile(w, 123470810, false, 0, false);
  CHECK(r.status == ReconStatus::DowntimeGap);
  CHECK_EQ(r.diffMl, 1999);
  CHECK(reconcile(w, 123468810, false, 0, false).status == ReconStatus::Ok);   // khớp thì không báo giả
  reconOpen(w, 8, 123468810, 0, 0, false);
  CHECK(!w.afterReboot);                                                   // cửa sổ mới không còn cờ reboot
}

TEST(recon_idle_window_is_ok) {
  ReconWindow w{};
  reconOpen(w, 1, 10000, 0, 0, false);
  ReconResult r = reconcile(w, 10000, false, 0, false);
  CHECK(r.status == ReconStatus::Ok);
  CHECK_EQ(r.meterMl, 0u);
}

TEST(recon_rollover_and_reset) {
  // Biên 9 chữ số (10^9) là giới hạn ĐỘ RỘNG trường (TOTAL_LEN), không phụ thuộc TOTAL_DECIMALS -> không nhân 10.
  ReconWindow w{};
  reconOpen(w, 1, 999999900, 0, 0, false);
  reconAddSale(w, saleMl(150, 3));           // 150 mL, khớp đúng delta quay vòng bên dưới (TOTAL_DECIMALS=3: 1:1 mL)
  ReconResult r = reconcile(w, 50, false, 0, false);       // quay vòng qua 10^9: (10^9 - 999999900) + 50 = 150
  CHECK(r.status == ReconStatus::Ok);
  CHECK_EQ(r.meterMl, 150u);
  reconOpen(w, 2, 500000, 0, 0, false);
  r = reconcile(w, 100, false, 0, false);                  // tụt giữa chừng -> reset (tổng ca?)
  CHECK(r.status == ReconStatus::Reset);
  CHECK_EQ(r.meterMl, 0u);
}

TEST(recon_counter_direction) {
  ReconWindow w{};
  reconOpen(w, 1, 1000, 10, 0, false);
  reconAddSale(w, saleMl(1000, 3));
  reconAddSale(w, saleMl(1000, 3));
  // lít khớp (delta tổng = 2000 mL = đúng Σ 2 giao dịch) nhưng trụ đếm 3 lần -> THIẾU theo số đếm.
  ReconResult r = reconcile(w, 3000, true, 13, false);
  CHECK(r.status == ReconStatus::Missing);
  CHECK_EQ(r.counterDelta, 3);
  CHECK(reconcile(w, 3000, true, 11, false).status == ReconStatus::Excess);
  CHECK(reconcile(w, 3000, true, 12, false).status == ReconStatus::Ok);
  CHECK(reconcile(w, 3000, true, 5, false).status == ReconStatus::Reset);
}

TEST(recon_sale_before_window_opens_is_ignored) {
  ReconWindow w{};
  reconAddSale(w, saleMl(5000, 3));
  CHECK(!w.open);
  CHECK_EQ(w.recordedMl, 0u);
  CHECK_EQ((unsigned)w.sales, 0u);
}

TEST(recon_report_policy_snapshot_every_4) {
  ReconWindow w{};
  ReconResult ok{ReconStatus::Ok, 0, 0, 0, -1, false};
  ReconResult miss{ReconStatus::Missing, 0, 0, 100, -1, false};
  w.index = 8;
  CHECK(reconShouldReport(w, ok));        // mốc dương định kỳ
  w.index = 9;
  CHECK(!reconShouldReport(w, ok));
  CHECK(reconShouldReport(w, miss));      // lệch thì luôn báo
}

// Ngan = RECON_ROUNDING_ML_PER_SALE x (sales + 1) — CHỨ KHÔNG PHẢI x sales suông: +1 để sales=0 (gap vua phat
// hien truoc khi chot duoc giao dich nao trong cua so, hoac cua so "boot") vẫn co MOT ngan lam tron co ban, thay
// vi ngan=0 khien chi vai mL nhieu dong ho (rat co the co ngay ca truoc giao dich dau) cung sinh bu gia + Telegram
// gia [sua 2026-12-21, review v0.8.0 bo sung].
TEST(within_rounding_budget_scales_with_sales_count_plus_one) {
  ReconWindow w{};
  w.sales = 2;
  CHECK(withinRoundingBudget(w, 16));    // 67,98 + 26,47 = 94,45 vs tong 94,466 -> lech 16 mL / 2 gd
  CHECK(withinRoundingBudget(w, 60));    // dung het ngan (20 mL x (2 gd + 1))
  CHECK(!withinRoundingBudget(w, 61));   // vuot 1 mL la vuot nguong
  w.sales = 1;
  CHECK(withinRoundingBudget(w, 1));     // 137,06 vs 137,061 -> lech 1 mL / 1 gd
  CHECK(withinRoundingBudget(w, 40));    // 20 mL x (1 gd + 1)
  CHECK(!withinRoundingBudget(w, 41));
  w.sales = 0;                          // chua gd nao duoc chot trong cua so (vd gap ngay sau ';' hoac boot)
  CHECK(withinRoundingBudget(w, 0));
  CHECK(withinRoundingBudget(w, 5));     // nhieu lam tron nho (+5 mL) ngay ca khi sales=0 -> KHONG bu
  CHECK(withinRoundingBudget(w, 20));    // 20 mL x (0 gd + 1) = dung het ngan
  CHECK(!withinRoundingBudget(w, 21));
  CHECK(!withinRoundingBudget(w, 16705));   // bai 3: lech THAT (16,705 L) phai vuot nguong, van bu
  CHECK(!withinRoundingBudget(w, -21));     // am cung tinh theo tri tuyet doi
}

TEST(seconds_roundtrip) {
  ClockTime t;
  rtc::fromSecondsSince2000(849731400, t);
  CHECK_EQ(t.year, 26); CHECK_EQ(t.month, 12); CHECK_EQ(t.day, 4);
  CHECK_EQ(t.hour, 20); CHECK_EQ(t.minute, 30); CHECK_EQ(t.second, 0);
  rtc::fromSecondsSince2000(762566399, t);   // 2024-02-29 23:59:59
  CHECK_EQ(t.month, 2); CHECK_EQ(t.day, 29); CHECK_EQ(t.second, 59);
  rtc::fromSecondsSince2000(762566400, t);   // 2024-03-01 00:00:00
  CHECK_EQ(t.month, 3); CHECK_EQ(t.day, 1);
  rtc::fromSecondsSince2000(3155759999UL, t);
  CHECK_EQ(t.year, 99); CHECK_EQ(t.month, 12); CHECK_EQ(t.day, 31); CHECK_EQ(t.hour, 23);
  ClockTime u{26, 12, 4, 20, 0, 0};
  CHECK_EQ(rtc::secondsSince2000(u), 849729600u);
}

TEST(recon_json_format) {
  ReconWindow w = window2Sales(849729600);                 // mở 2026-12-04 20:00
  ReconResult r = reconcile(w, 123470810, false, 0, false);
  char out[448];
  size_t n = buildReconJson(out, sizeof out, "ST01", 1, w, r, 849730500);   // đóng 20:15
  CHECK_STR(out, "{\"stationId\":\"ST01\",\"dispenser\":\"01\",\"reconId\":\"ST01-01-W7\",\"windowIndex\":7,"
                 "\"status\":\"MISSING\",\"totalStart\":123456780,\"totalEnd\":123470810,\"totalDecimals\":3,"
                 "\"meterMl\":14030,\"recordedMl\":12031,\"diffMl\":1999,\"sales\":2,\"counterDelta\":null,"
                 "\"afterReboot\":false,\"forced\":false,"
                 "\"from\":\"2026-12-04T20:00:00+07:00\",\"to\":\"2026-12-04T20:15:00+07:00\"}");
  CHECK_EQ(n, (size_t)339);

  ReconWindow w2{};
  reconOpen(w2, 3, 5, 0, 0, false);                        // không có RTC
  ReconResult r2 = reconcile(w2, 1, false, 0, false);
  buildReconJson(out, sizeof out, "ST01", 2, w2, r2, 0);
  CHECK(strstr(out, "\"status\":\"RESET\"") != nullptr);
  CHECK(strstr(out, "\"from\":null,\"to\":null}") != nullptr);
}

TEST(recon_id_is_window_index_not_numbers) {   // 2 lần lệch y hệt số liệu vẫn là 2 biên bản khác nhau
  char a[448], b[448];
  ReconWindow w = window2Sales();
  ReconResult r = reconcile(w, 123470810, false, 0, false);
  buildReconJson(a, sizeof a, "ST01", 1, w, r, 0);
  w.index = 8;
  buildReconJson(b, sizeof b, "ST01", 1, w, r, 0);
  CHECK(strstr(a, "\"reconId\":\"ST01-01-W7\"") != nullptr);
  CHECK(strstr(b, "\"reconId\":\"ST01-01-W8\"") != nullptr);
}

TEST(recon_json_worst_case_fits_and_overflow_is_safe) {
  ReconWindow w{};
  reconOpen(w, 4294967295UL, 999999999, 0, 3155759999UL, true);
  w.afterReboot = true;
  w.recordedMl = 4294967295UL;
  w.sales = 65535;
  ReconResult r{ReconStatus::DowntimeGap, 999999999, 4294967295UL, -2147483647L - 1, 2147483647L, true};
  char out[448];
  size_t n = buildReconJson(out, sizeof out, "AAAAAAAAAAAAAAAA", 16, w, r, 3155759999UL);
  CHECK_EQ(n, (size_t)411);                       // đo bằng Python; buffer poller/uploader = 448
  CHECK_EQ(buildReconJson(out, 100, "ST01", 1, w, r, 0), (size_t)0);
}

// ---------- bản ghi bền /SEQ (seq + cửa sổ đối soát) ----------
TEST(pump_record_roundtrip) {
  PumpRecord r{};
  r.seq = 123; r.fp = 0xDEADBEEF; r.gen = 5;
  r.win = window2Sales(849729600);
  r.win.afterReboot = true;                       // KHÔNG được lưu
  char line[140];
  size_t n = formatPumpRecord(line, sizeof line, r);
  CHECK_STR(line, "123 3735928559 5 1 7 849729600 123456780 0 12031 2 3048547011\n");
  CHECK_EQ(n, (size_t)62);
  PumpRecord x{};
  CHECK(parsePumpRecord(line, x));
  CHECK_EQ(x.seq, 123u); CHECK_EQ(x.fp, 0xDEADBEEFu); CHECK_EQ(x.gen, 5u);
  CHECK(x.win.open); CHECK(!x.win.forcedOpen); CHECK(!x.win.afterReboot);
  CHECK_EQ(x.win.index, 7u); CHECK_EQ(x.win.startTotal, 123456780u);
  CHECK_EQ(x.win.recordedMl, 12031u); CHECK_EQ((unsigned)x.win.sales, 2u);
}

TEST(pump_record_rejects_torn_write_and_reads_old_format) {
  PumpRecord x{};
  CHECK(!parsePumpRecord("123 3735928559 5 1 7 849729600 123456780 0 12031 2 3048547010\n", x));   // check sai
  CHECK(!parsePumpRecord("123 3735928559 5 1 7 8497", x));                                       // ghi dở
  CHECK(!parsePumpRecord("", x));
  CHECK(parsePumpRecord("42 7 2779096456\n", x));                    // firmware 0.2/0.3: chỉ seq/fp
  CHECK_EQ(x.seq, 42u); CHECK_EQ(x.fp, 7u); CHECK_EQ(x.gen, 0u);
  CHECK(!x.win.open); CHECK_EQ(x.win.index, 0u);                     // chưa có cửa sổ -> lấy mốc, không báo giả
  char big[160];
  PumpRecord m{};
  m.seq = m.fp = m.gen = 0xFFFFFFFFUL;
  m.win.open = m.win.forcedOpen = true;
  m.win.index = m.win.fromSec = m.win.startTotal = m.win.startCount = m.win.recordedMl = 0xFFFFFFFFUL;
  m.win.sales = 65535;
  CHECK_EQ(formatPumpRecord(big, sizeof big, m), (size_t)107);        // vừa buffer 140 trong txqueue.cpp
  CHECK(parsePumpRecord(big, x));
  CHECK(x.win.forcedOpen);
}

TEST(pump_record_pick_newest) {
  PumpRecord a{}, b{}, out{};
  a.gen = 6; a.seq = 10;
  b.gen = 7; b.seq = 10;               // cùng seq, b ghi sau (vd đóng cửa sổ)
  CHECK(pickPumpRecord(true, a, true, b, out));
  CHECK_EQ(out.gen, 7u);
  CHECK(pickPumpRecord(true, a, false, b, out));
  CHECK_EQ(out.gen, 6u);
  PumpRecord oa{}, ob{};                // định dạng cũ: gen = 0 -> theo seq
  oa.seq = 5; ob.seq = 6;
  CHECK(pickPumpRecord(true, oa, true, ob, out));
  CHECK_EQ(out.seq, 6u);
  CHECK(!pickPumpRecord(false, a, false, b, out));
}

// =====================================================================
// 7. Đọc-khi-SETTLED + đọc-kép xác nhận (§12.2)
// =====================================================================
TEST(stable_needs_two_identical_reads) {
  StableRead s;
  stableStart(s);
  CHECK(stableFeed(s, 100, 2, 5) == Stable::More);
  CHECK(stableFeed(s, 100, 2, 5) == Stable::Confirmed);
  CHECK_EQ(s.value, 100u);
  CHECK_EQ((unsigned)s.tries, 2u);
}

TEST(stable_unsettled_then_settled_takes_final_value) {
  // 19980 (chưa chốt) -> 20000 -> 20000: nhận 20000, không bao giờ nhận 19980
  StableRead s;
  stableStart(s);
  CHECK(stableFeed(s, txnKey(txn(19980, true)), 2, 5) == Stable::More);
  CHECK(stableFeed(s, txnKey(txn(20000, true)), 2, 5) == Stable::More);
  CHECK(stableFeed(s, txnKey(txn(20000, true)), 2, 5) == Stable::Confirmed);
  CHECK_EQ(s.value, txnKey(txn(20000, true)));
}

TEST(stable_gives_up_while_value_keeps_moving) {
  StableRead s;
  stableStart(s);
  CHECK(stableFeed(s, 1, 2, 5) == Stable::More);
  CHECK(stableFeed(s, 2, 2, 5) == Stable::More);
  CHECK(stableFeed(s, 3, 2, 5) == Stable::More);
  CHECK(stableFeed(s, 4, 2, 5) == Stable::More);
  CHECK(stableFeed(s, 5, 2, 5) == Stable::GaveUp);
  stableStart(s);                                      // lần quét sau bắt đầu lại sạch
  CHECK(stableFeed(s, 5, 2, 5) == Stable::More);
  CHECK(stableFeed(s, 5, 2, 5) == Stable::Confirmed);
}

TEST(stable_match_on_last_allowed_try_still_confirms) {
  StableRead s;
  stableStart(s);
  for (uint32_t v = 1; v <= 3; v++) CHECK(stableFeed(s, v, 2, 4) == Stable::More);
  CHECK(stableFeed(s, 3, 2, 4) == Stable::Confirmed);  // lần thứ 4 = max nhưng đã khớp -> nhận
}

TEST(stable_need_one_disables_confirmation) {
  StableRead s;
  stableStart(s);
  CHECK(stableFeed(s, 42, 1, 5) == Stable::Confirmed);
}

TEST(stable_three_reads_mode) {
  StableRead s;
  stableStart(s);
  CHECK(stableFeed(s, 7, 3, 6) == Stable::More);
  CHECK(stableFeed(s, 7, 3, 6) == Stable::More);
  CHECK(stableFeed(s, 8, 3, 6) == Stable::More);      // nhảy -> đếm lại từ 1
  CHECK(stableFeed(s, 8, 3, 6) == Stable::More);
  CHECK(stableFeed(s, 8, 3, 6) == Stable::Confirmed);
}

TEST(txn_key_separates_readings) {
  CHECK_EQ(txnKey(txn(20000, true)), txnKey(txn(20000, true)));
  CHECK(txnKey(txn(19980, true)) != txnKey(txn(20000, true)));
  CHECK(txnKey(txn(20000, true, 1007)) != txnKey(txn(20000, true, 1008)));
  // Khung thật không có trường giờ -> không còn trường hợp "chỉ khác giờ" để phân biệt (xem
  // fingerprint_ignores_status_but_not_sale_fields phía trên).
}

TEST(commit_flow_with_confirmation_uses_settled_amount) {
  // Mô phỏng poller: đang bơm -> lần đọc "xong" đầu là 19980 (đủ điều kiện chốt) -> đọc lại tới khi đứng.
  uint8_t st = PUMP_ST_UNKNOWN;
  CHECK(!evaluateReading(st, true, 0, txn(15000, false)));
  PumpTxn first = txn(19980, true);
  CHECK(evaluateReading(st, true, 0, first));
  StableRead s;
  stableStart(s);
  PumpTxn pending = first;
  Stable r = stableFeed(s, txnKey(first), READ_CONFIRM_COUNT, READ_CONFIRM_MAX_TRIES);
  const PumpTxn rereads[] = {txn(20000, true), txn(20000, true)};
  for (const PumpTxn& t : rereads) {
    if (r != Stable::More) break;
    pending = t;
    r = stableFeed(s, txnKey(t), READ_CONFIRM_COUNT, READ_CONFIRM_MAX_TRIES);
  }
  CHECK(r == Stable::Confirmed);
  CHECK_EQ(pending.amount, 20000u);
  CHECK(!evaluateReading(st, true, pending.fp, txn(20000, true)));   // vòng sau: không chốt lại
}

TEST(forced_close_total_never_dips_below_window_start) {
  // TOTAL_DECIMALS = 3 [Verified §14]: mlToTotalUnits là phép đồng nhất -> không còn làm tròn /10 như giả thuyết
  // cũ (nguồn gốc lệch 1 đơn vị trước đây). Vẫn cần kẹp về mốc mở khi sai số đọc thực tế (đồng hồ/lít đang bơm
  // đọc ở 2 thời điểm hơi khác nhau) làm mốc đóng tụt NHẸ dưới mốc mở, để không báo RESET giả.
  CHECK_EQ(forcedCloseTotal(12345678u + 1796u, 1797, true, 12345678u), 12345678u);          // tụt 1 mL: kẹp về mốc mở
  CHECK_EQ(forcedCloseTotal(12345678u + 2000u, 1797, true, 12345678u), 12345678u + 203u);    // bình thường: chỉ trừ
  CHECK_EQ(forcedCloseTotal(12345678u - 300u, 0, true, 12345678u), 12345678u - 300u);        // tụt 300 mL (> dung sai 250): RESET thật, giữ
  CHECK_EQ(forcedCloseTotal(1500u, 1000, false, 0), 500u);                                   // chưa có cửa sổ: không kẹp
  ReconWindow w{};
  reconOpen(w, 1, 12345678u, 0, 0, false);
  CHECK(reconcile(w, forcedCloseTotal(12345678u + 1796u, 1797, true, w.startTotal), false, 0, true).status == ReconStatus::Ok);
}

// =====================================================================
// 8. Giao dịch BÙ (lớp 2-3) + whitelist lệnh gửi — CLAUDE.md §14 mục 11.2/11.6
// =====================================================================
TEST(sendable_cmd_whitelist_only_read_commands) {
  CHECK(isSendableCmd(CMD_READ_TXN));
  CHECK(isSendableCmd(CMD_READ_PRICE));
  CHECK(isSendableCmd(CMD_READ_TOTAL));
  CHECK(!isSendableCmd('2'));   // ghi giá — CẤM
  CHECK(!isSendableCmd('8'));   // ghi tổng ca — CẤM
  CHECK(!isSendableCmd('9'));   // ghi giờ — CẤM
  CHECK(!isSendableCmd('6'));   // chưa biết là gì — không gửi
  CHECK(!isSendableCmd('a'));
}

TEST(peek_status_reads_even_when_amount_or_volume_wiped) {
  char st[3];
  // Khung hợp lệ bình thường: peekStatus khớp với status trong PumpTxn đã parse.
  const char* ok = txnPayload(120000, 581, "02");
  CHECK(peekStatus(ok, (uint8_t)strlen(ok), st));
  CHECK_STR(st, "02");
  // Khung bị xoá (';'): parseTxn từ chối cả khung, nhưng peekStatus vẫn đọc được 2 ký tự trạng thái cuối.
  const char* wiped = txnPayloadRaw(";;;;;;;;", ";;;;;;;;", "12");
  CHECK(peekStatus(wiped, (uint8_t)strlen(wiped), st));
  CHECK_STR(st, "12");
  PumpTxn t{};
  CHECK(!parse(wiped, t));   // xác nhận parseTxn vẫn từ chối khung này
  // Quá ngắn / trạng thái không phải số -> false.
  CHECK(!peekStatus("123", 3, st));
  const char* badSt = txnPayloadRaw("0012000:", "0000558:", "x8");
  CHECK(!peekStatus(badSt, (uint8_t)strlen(badSt), st));
}

// Ảnh chụp lần "đang bơm" cuối trước khi giao dịch bị xoá — khớp đúng ví dụ thật trong capture (§14 mục 5e):
// 835.000đ / 16,70 L, giá 50.000đ/L. gapMl = 16.705 L (từ chênh đồng hồ tổng) -> giao dịch bù ≈ 835.250đ.
static PumpTxn last18Sample() {
  PumpTxn t{};
  t.amount = 835000; t.volumeRaw = 1670; t.decimals = 2;   // 16,70 L
  t.status[0] = '0'; t.status[1] = TXN_STATUS_PUMPING; t.status[2] = 0;
  t.done = false;
  return t;
}

TEST(build_gap_txn_matches_real_capture_example) {
  PumpTxn last18 = last18Sample();
  uint32_t price = derivePrice(last18);
  CHECK_EQ(price, 50000u);
  PumpTxn gap;
  CHECK(buildGapTxn(16705, price, gap));
  CHECK_EQ(gap.volumeRaw, 1671u);     // 16.705 L làm tròn nửa lên ở 2 số lẻ -> 16,71
  CHECK_EQ(gap.decimals, 2u);
  CHECK_EQ(gap.amount, 835250u);      // 16.705 L x 50.000đ = 835.250đ — khớp §14 mục 5e
  CHECK(gap.done);
  CHECK_STR(gap.status, "02");
}

TEST(build_gap_txn_rejects_when_no_usable_data) {
  PumpTxn gap;
  CHECK(!buildGapTxn(0, 50000, gap));                  // không thiếu gì -> không bù
  CHECK(!buildGapTxn(5000, 0, gap));                    // không biết giá (không last18 lẫn không giá boot) -> không bù
}

TEST(build_gap_txn_json_has_metadata_not_separate_txn) {
  PumpTxn last18 = last18Sample();
  uint32_t price = derivePrice(last18);
  PumpTxn gap;
  CHECK(buildGapTxn(16705, price, gap));
  char out[384];
  size_t n = buildGapTxnJson(out, sizeof out, "ST01", 1, 5, "RON 95-III", price, gap, "immediate", &last18, nullptr);
  CHECK_STR(out, "{\"stationId\":\"ST01\",\"dispenser\":\"01\",\"pumpCode\":\"5\",\"deviceTxId\":\"ST01-01-5\","
                 "\"fuelType\":\"RON 95-III\",\"unitPrice\":50000,\"volume\":16.71,\"amount\":835250,"
                 "\"finishedAt\":null,\"gapFill\":true,\"gapReason\":\"immediate\","
                 "\"gapMeta\":{\"lastActiveAmount\":835000,\"lastActiveVolume\":16.70}}");
  CHECK_EQ(n, strlen(out));
}

TEST(build_gap_txn_json_without_metadata_when_boot_has_no_last18) {
  // Phát hiện lúc khởi động, chưa từng thấy trụ "đang bơm" trong phiên này -> không có last18 để làm metadata,
  // dùng thẳng giá đọc được lúc boot (CLAUDE.md §14 mục 12).
  PumpTxn gap;
  CHECK(buildGapTxn(10000, 50000, gap));   // 10 L x 50.000đ = 500.000đ
  CHECK_EQ(gap.amount, 500000u);
  char out[384];
  size_t n = buildGapTxnJson(out, sizeof out, "ST01", 1, 9, "RON 95-III", 50000, gap, "boot", nullptr, nullptr);
  CHECK_STR(out, "{\"stationId\":\"ST01\",\"dispenser\":\"01\",\"pumpCode\":\"9\",\"deviceTxId\":\"ST01-01-9\","
                 "\"fuelType\":\"RON 95-III\",\"unitPrice\":50000,\"volume\":10.00,\"amount\":500000,"
                 "\"finishedAt\":null,\"gapFill\":true,\"gapReason\":\"boot\"}");
  CHECK_EQ(n, strlen(out));
}

TEST(rtc_parse_rejects_out_of_range_fields_before_narrowing) {
  ClockTime t;
  CHECK(!rtc::parse("2026-257-04 20:30:00", t));   // 257 & 0xFF = 1 -> từng lọt thành tháng 1
  CHECK(!rtc::parse("2026-12-04 276:30:00", t));
  CHECK(rtc::parse("2026-12-04 20:30:00", t));
}

int main() {
  for (int i = 0; i < g_count; i++) {
    g_test = g_tests[i].name;
    int before = g_fail;
    g_tests[i].fn();
    printf("%s %s\n", g_fail == before ? "PASS" : "FAIL", g_test);
  }
  printf("\n%d tests, %d checks passed, %d failed\n", g_count, g_pass, g_fail);
  return g_fail == 0 ? 0 : 1;
}
