#include "fake_hw.h"
#include <Ethernet.h>
#include <SD.h>
#include <Wire.h>
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include "clock_time.h"
#include "board.h"   // PIN_RS485_DE, PUMP_DE_TX_LEVEL: bus giả tôn trọng chiều DE như MAX485 thật

namespace fs = std::filesystem;

// ======================= đồng hồ =======================
static uint32_t g_millis = 0;
uint32_t millis() { return g_millis; }
uint32_t micros() { return g_millis * 1000UL; }
void delay(uint32_t ms) { g_millis += ms; }
void delayMicroseconds(uint32_t) {}
void pinMode(uint8_t, uint8_t) {}
static uint8_t g_pins[100];
void digitalWrite(uint8_t pin, uint8_t value) { if (pin < 100) g_pins[pin] = value; }
namespace fake { uint32_t busBytesDropped = 0; }
static bool deTransmitting() { return g_pins[PIN_RS485_DE] == PUMP_DE_TX_LEVEL; }

namespace fake {
void setMillis(uint32_t ms) { g_millis = ms; }
void advance(uint32_t ms) { g_millis += ms; }

// ======================= log =======================
std::vector<std::string> logLines;
bool echoLog = false;
static std::string g_logLine;

int logCount(const char* needle) {
  int n = 0;
  for (auto& l : logLines) if (l.find(needle) != std::string::npos) n++;
  return n;
}
void dumpLog(size_t lastN) {
  size_t from = logLines.size() > lastN ? logLines.size() - lastN : 0;
  for (size_t i = from; i < logLines.size(); i++) printf("    | %s\n", logLines[i].c_str());
}

// ======================= RTC =======================
bool rtcPresent = true;
static int64_t g_rtcBase = 850000000;   // ~2026-12 tính từ 2000
void rtcSetNow(uint32_t s) { g_rtcBase = (int64_t)s - g_millis / 1000; }
uint32_t rtcNow() { return (uint32_t)(g_rtcBase + g_millis / 1000); }

// ======================= SD =======================
static std::string g_sdRoot;
std::string sdFailWritePrefix;
bool sdCorruptNextWrite = false;
void sdMount(const std::string& root) { g_sdRoot = root; }
std::string sdHostPath(const std::string& cardPath) { return g_sdRoot + cardPath; }
bool sdWriteFile(const std::string& cardPath, const std::string& content) {
  fs::create_directories(fs::path(sdHostPath(cardPath)).parent_path());
  std::ofstream f(sdHostPath(cardPath), std::ios::binary | std::ios::trunc);
  f << content;
  return (bool)f;
}
bool sdReadFile(const std::string& cardPath, std::string& out) {
  std::ifstream f(sdHostPath(cardPath), std::ios::binary);
  if (!f) return false;
  std::stringstream ss;
  ss << f.rdbuf();
  out = ss.str();
  return true;
}
std::vector<std::string> sdList(const std::string& cardDir) {
  std::vector<std::string> out;
  std::error_code ec;
  for (auto& e : fs::directory_iterator(sdHostPath(cardDir), ec))
    if (e.is_regular_file()) out.push_back(e.path().filename().string());
  std::sort(out.begin(), out.end());
  return out;
}

// ======================= trụ bơm =======================
static Pump g_pumps[100];
uint32_t busRequests = 0;
uint32_t busRequestsByCmd[128] = {0};
Pump& pump(uint8_t addr) { return g_pumps[addr]; }

uint32_t Pump::currentVolMl() const {
  return active ? (uint32_t)((uint64_t)(g_millis - startedAt) * rateMlPerS / 1000) : doneVolMl;
}
void Pump::start() { active = true; startedAt = g_millis; }
void Pump::finishWith(uint32_t volMl) {
  active = false;
  doneVolMl = volMl;
  doneAmount = (uint32_t)((uint64_t)volMl * price / 1000);
  totalMl += volMl;
}
void Pump::finish() { finishWith(currentVolMl()); }
void Pump::hiddenSale(uint32_t volMl) { totalMl += volMl; }

// Mã hoá 1 trường 8 ký tự kiểu lệnh 3 thật: hàng đơn vị đứng TRƯỚC, vị trí không có chữ số -> ':' (không phải
// '0'); value == 0 -> cả 8 ký tự ':' — [Verified] CLAUDE.md §14. out phải có >= 9 byte (8 ký tự + NUL).
static void encode8(uint32_t value, char* out) {
  for (uint8_t i = 0; i < 8; i++) {
    out[i] = value == 0 ? ':' : (char)('0' + value % 10);
    if (value) value /= 10;
  }
  out[8] = 0;
}

// addrStr: CHÍNH chuỗi địa chỉ mà MASTER vừa gửi (bus giả echo lại nguyên văn — trụ thật đánh địa chỉ >= 10 thế
// nào vẫn là [Unknown], CLAUDE.md §14, nên echo verbatim là giả định an toàn nhất, không cần biết PUMP_ADDR_WIDTH).
static std::string pumpReply(Pump& p, char cmd, const std::string& addrStr) {
  if (!p.script[(uint8_t)cmd].empty()) {
    std::string s = p.script[(uint8_t)cmd].front();
    p.script[(uint8_t)cmd].pop_front();
    return s;
  }
  char out[40];
  switch (cmd) {
    case '3': {
      uint32_t volMl = p.currentVolMl(), amount = p.doneAmount;
      if (p.active) amount = (uint32_t)((uint64_t)volMl * p.price / 1000);
      uint32_t volRaw = (volMl + 5) / 10;   // mL -> centilít (VOLUME_DECIMALS=2), làm tròn nửa lên
      char a8[9], v8[9];
      encode8(amount, a8);
      encode8(volRaw, v8);
      // status[0] = cờ [Unknown] (§14 mục 7, luôn '0' trong giả lập); status[1] = '8' đang bơm / '2' vừa xong.
      snprintf(out, sizeof out, "%s%s%s0%c", addrStr.c_str(), a8, v8, p.active ? '8' : '2');
      return out;
    }
    case '4': snprintf(out, sizeof out, "%s%05luS0", addrStr.c_str(), (unsigned long)p.price); return out;
    case '7': {   // đồng hồ tổng (lệnh 7, KHÔNG phải lệnh 6) — trả THẲNG mL, 9 chữ số
      uint32_t ml = p.totalMl + (p.active ? p.currentVolMl() : 0);
      snprintf(out, sizeof out, "%s%09luS0", addrStr.c_str(), (unsigned long)ml);
      return out;
    }
  }
  return "!TIMEOUT";
}

// ======================= backend =======================
static Server g_server;
Server& server() { return g_server; }
size_t Server::count(const char* suffix) const {
  size_t n = 0, k = strlen(suffix);
  for (auto& p : posts) if (p.path.size() >= k && p.path.compare(p.path.size() - k, k, suffix) == 0) n++;
  return n;
}

std::string jsonField(const std::string& body, const char* key) {
  std::string k = std::string("\"") + key + "\":";
  size_t i = body.find(k);
  if (i == std::string::npos) return "";
  i += k.size();
  if (i < body.size() && body[i] == '"') {
    size_t j = body.find('"', i + 1);
    return body.substr(i + 1, j - i - 1);
  }
  size_t j = body.find_first_of(",}", i);
  return body.substr(i, j - i);
}

struct Session {
  std::string req, resp;
  size_t pos = 0;
  bool open = true;
};
static std::map<int, Session> g_sessions;
static int g_nextSession = 1;

static std::string header(const std::string& req, const char* name) {
  std::string n = std::string("\r\n") + name + ": ";
  size_t i = req.find(n);
  if (i == std::string::npos) return "";
  i += n.size();
  return req.substr(i, req.find("\r\n", i) - i);
}

static void handle(Session& s) {
  size_t he = s.req.find("\r\n\r\n");
  if (he == std::string::npos) return;
  size_t len = (size_t)atol(header(s.req, "Content-Length").c_str());
  if (s.req.size() < he + 4 + len) return;
  Post p;
  size_t sp1 = s.req.find(' '), sp2 = s.req.find(' ', sp1 + 1);
  p.path = s.req.substr(sp1 + 1, sp2 - sp1 - 1);
  p.body = s.req.substr(he + 4, len);
  p.apiKey = header(s.req, "X-Api-Key");
  p.contentType = header(s.req, "Content-Type");
  p.txid = jsonField(p.body, "deviceTxId");
  p.at = g_millis;
  g_server.posts.push_back(p);
  bool ok = g_server.status >= 200 && g_server.status < 300;
  if (ok && p.path == "/api/v1/ingest/transaction" && !p.txid.empty()) g_server.storedTx.insert(p.txid);
  if (ok && p.path == "/api/v1/ingest/reconciliation") {
    std::string id = jsonField(p.body, "reconId");
    if (g_server.reconIds.insert(id).second) g_server.recon.push_back(p.body);
  }
  if (g_server.dropResponses > 0) {   // đã xử lý, nhưng phản hồi không tới thiết bị
    g_server.dropResponses--;
    s.open = false;
    return;
  }
  char r[96];
  snprintf(r, sizeof r, "HTTP/1.1 %d \r\nContent-Type: application/json\r\nContent-Length: 2\r\n\r\n{}", g_server.status);
  s.resp = r;
}

}  // namespace fake

using namespace fake;

// ======================= Serial =======================
HardwareSerial Serial(0);
HardwareSerial Serial1(1);
HardwareSerial Serial2(2);
HardwareSerial Serial3(3);
static std::deque<uint8_t> g_busRx;
static std::string g_busPending;   // trụ đã trả lời nhưng MASTER còn giữ DE ở chiều phát -> chưa nghe được

static void deliverPending() {
  if (g_busPending.empty() || deTransmitting()) return;
  for (char ch : g_busPending) g_busRx.push_back((uint8_t)ch);
  g_busPending.clear();
}
static std::string g_busTx;

int HardwareSerial::available() {
  if (port_ == 0) return 0;
  deliverPending();
  return (int)g_busRx.size();
}
int HardwareSerial::read() {
  if (port_ == 0) return -1;
  deliverPending();
  if (g_busRx.empty()) return -1;
  int c = g_busRx.front();
  g_busRx.pop_front();
  return c;
}
size_t HardwareSerial::write(uint8_t c) {
  if (port_ == 0) { print((char)c); return 1; }
  if (port_ != PUMP_BUS) return 1;                    // cổng không nối trụ
  if (!deTransmitting()) { busBytesDropped++; return 1; }   // DE đang ở chiều nghe: MAX485 không đẩy byte ra bus
  if (c == '<') g_busTx.clear();
  g_busTx.push_back((char)c);
  // "<A[A] c S d>" -> trụ A[A], lệnh c, hậu tố Sd — MỌI câu hỏi đều có hậu tố này ([Verified] CLAUDE.md §14).
  if (c == '>' && g_busTx.size() >= 6 && g_busTx[g_busTx.size() - 3] == 'S') {
    std::string content = g_busTx.substr(1, g_busTx.size() - 2);   // bỏ '<' '>'
    char cmd = content[content.size() - 3];
    std::string addrStr = content.substr(0, content.size() - 3);
    busRequests++;
    busRequestsByCmd[(uint8_t)cmd]++;
    int addr = atoi(addrStr.c_str());
    if (addr > 0 && addr < 100 && g_pumps[addr].present) {
      std::string payload = pumpReply(g_pumps[addr], cmd, addrStr);
      if (payload != "!TIMEOUT") {
        g_busPending = "<" + payload + ">";   // tới tai MASTER chỉ khi DE đã về chiều nghe
      }
    }
    g_busTx.clear();
  }
  return 1;
}
size_t HardwareSerial::write(const uint8_t* buf, size_t n) {
  for (size_t i = 0; i < n; i++) write(buf[i]);
  return n;
}
void HardwareSerial::print(char c) {
  if (c == '\n') { println(""); return; }
  if (c != '\r') g_logLine.push_back(c);
}
void HardwareSerial::print(const char* s) { while (*s) print(*s++); }
void HardwareSerial::print(unsigned long v) {
  char b[16];
  snprintf(b, sizeof b, "%lu", v);
  print(b);
}
void HardwareSerial::print(long v) {
  char b[16];
  snprintf(b, sizeof b, "%ld", v);
  print(b);
}
void HardwareSerial::println(const char* s) {
  print(s);
  logLines.push_back(g_logLine);
  if (echoLog) printf("    | %s\n", g_logLine.c_str());
  g_logLine.clear();
}

// ======================= EthernetClient =======================
int EthernetClient::connect(const char*, uint16_t) {
  stop();
  if (!g_server.up) { g_millis += timeout_; return 0; }   // W5500 chặn tới hết connection timeout
  id_ = g_nextSession++;
  g_sessions[id_] = Session{};
  return 1;
}
uint8_t EthernetClient::connected() {
  auto it = g_sessions.find(id_);
  if (it == g_sessions.end()) return 0;
  return it->second.open || it->second.pos < it->second.resp.size();
}
int EthernetClient::available() {
  auto it = g_sessions.find(id_);
  return it == g_sessions.end() ? 0 : (int)(it->second.resp.size() - it->second.pos);
}
int EthernetClient::read() {
  auto it = g_sessions.find(id_);
  if (it == g_sessions.end() || it->second.pos >= it->second.resp.size()) return -1;
  return (uint8_t)it->second.resp[it->second.pos++];
}
size_t EthernetClient::write(const uint8_t* buf, size_t n) {
  auto it = g_sessions.find(id_);
  if (it == g_sessions.end() || !it->second.open) return 0;
  it->second.req.append((const char*)buf, n);
  handle(it->second);
  return n;
}
void EthernetClient::stop() {
  if (id_ >= 0) g_sessions.erase(id_);
  id_ = -1;
}

// ======================= SD =======================
SDClass SD;

struct FakeFileState {
  bool dir = false;
  std::string cardPath, name;
  std::vector<std::string> entries;   // thư mục: tên con (thứ tự NGƯỢC — FAT không hứa thứ tự)
  size_t entryPos = 0;
  std::string data;                   // file đọc: nội dung
  size_t pos = 0;
  FILE* wf = nullptr;                 // file ghi
  bool open = true;
};

static std::string baseName(const std::string& p) {
  size_t i = p.find_last_of('/');
  return i == std::string::npos ? p : p.substr(i + 1);
}

bool SDClass::begin(uint8_t) { return fs::is_directory(g_sdRoot); }
bool SDClass::exists(const char* path) { return fs::exists(sdHostPath(path)); }
bool SDClass::mkdir(const char* path) {
  std::error_code ec;
  fs::create_directories(sdHostPath(path), ec);
  return fs::is_directory(sdHostPath(path));
}
bool SDClass::remove(const char* path) {
  std::error_code ec;
  return fs::is_regular_file(sdHostPath(path)) && fs::remove(sdHostPath(path), ec);
}
File SDClass::open(const char* path, uint8_t mode) {
  std::string host = sdHostPath(path);
  auto st = std::make_shared<FakeFileState>();
  st->cardPath = path;
  st->name = baseName(path);
  if (fs::is_directory(host)) {
    st->dir = true;
    for (auto& e : fs::directory_iterator(host)) st->entries.push_back(e.path().filename().string());
    std::sort(st->entries.rbegin(), st->entries.rend());
    return File(st);
  }
  if (mode == FILE_WRITE) {
    if (!sdFailWritePrefix.empty() && std::string(path).rfind(sdFailWritePrefix, 0) == 0) return File();
    if (!fs::is_directory(fs::path(host).parent_path())) return File();
    st->wf = fopen(host.c_str(), "ab");
    return st->wf ? File(st) : File();
  }
  if (!sdReadFile(path, st->data)) return File();
  return File(st);
}

File::operator bool() const { return s_ && s_->open; }
bool File::isDirectory() const { return s_ && s_->dir; }
const char* File::name() const { return s_ ? s_->name.c_str() : ""; }
File File::openNextFile() {
  if (!s_ || !s_->dir || s_->entryPos >= s_->entries.size()) return File();
  std::string child = s_->cardPath + "/" + s_->entries[s_->entryPos++];
  File f = SD.open(child.c_str(), FILE_READ);
  return f;
}
int File::available() { return s_ && !s_->dir && !s_->wf ? (int)(s_->data.size() - s_->pos) : 0; }
uint32_t File::size() { return s_ && !s_->dir ? (uint32_t)s_->data.size() : 0; }
int File::read() { return available() > 0 ? (uint8_t)s_->data[s_->pos++] : -1; }
int File::read(void* buf, size_t n) {
  size_t k = std::min(n, (size_t)available());
  if (k) memcpy(buf, s_->data.data() + s_->pos, k);
  if (s_) s_->pos += k;
  return (int)k;
}
size_t File::write(const uint8_t* buf, size_t n) { return s_ && s_->wf ? fwrite(buf, 1, n, s_->wf) : 0; }
void File::close() {
  if (!s_) return;
  if (s_->wf) {
    fclose(s_->wf);
    s_->wf = nullptr;
    // Mô phỏng sync() thất bại ÂM THẦM: close() (ở cả firmware thật lẫn fake này) không có cách nào báo lỗi
    // ra ngoài -> ghi đè nội dung khác trên "thẻ" sau khi đã "đóng file thành công" cho code firmware thấy.
    if (sdCorruptNextWrite) {
      sdCorruptNextWrite = false;
      std::ofstream f(sdHostPath(s_->cardPath), std::ios::binary | std::ios::trunc);
      f << "CORRUPT";
    }
  }
  s_->open = false;
}

// ======================= Wire (DS1307) =======================
TwoWire Wire;
static uint8_t bcd(uint8_t v) { return (uint8_t)(((v / 10) << 4) | (v % 10)); }
static uint8_t unbcd(uint8_t v) { return (uint8_t)((v >> 4) * 10 + (v & 0x0F)); }

void TwoWire::beginTransmission(uint8_t addr) { addr_ = addr; txLen_ = 0; }
size_t TwoWire::write(uint8_t b) {
  if (txLen_ < sizeof tx_) tx_[txLen_++] = b;
  return 1;
}
uint8_t TwoWire::endTransmission() {
  if (!rtcPresent || addr_ != 0x68) return 2;   // NACK
  if (txLen_ >= 8 && tx_[0] == 0) {            // ghi giờ: giây phút giờ thứ ngày tháng năm
    ClockTime t;
    t.second = unbcd(tx_[1] & 0x7F); t.minute = unbcd(tx_[2]); t.hour = unbcd(tx_[3] & 0x3F);
    t.day = unbcd(tx_[5]); t.month = unbcd(tx_[6]); t.year = unbcd(tx_[7]);
    rtcSetNow(rtc::secondsSince2000(t));
  }
  return 0;
}
uint8_t TwoWire::requestFrom(uint8_t addr, uint8_t n) {
  if (!rtcPresent || addr != 0x68) return 0;
  ClockTime t;
  rtc::fromSecondsSince2000(rtcNow(), t);
  uint8_t regs[7] = {bcd(t.second), bcd(t.minute), bcd(t.hour), 1, bcd(t.day), bcd(t.month), bcd(t.year)};
  rxLen_ = n > 7 ? 7 : n;
  memcpy(rx_, regs, rxLen_);
  rxPos_ = 0;
  return rxLen_;
}
int TwoWire::read() { return rxPos_ < rxLen_ ? rx_[rxPos_++] : -1; }
