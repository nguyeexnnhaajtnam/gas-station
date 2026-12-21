#include "txqueue.h"
#include <SD.h>
#include "log.h"

#define SEQDIR "/SEQ"

static bool parseQueueName(const char* name, uint32_t& n) {   // "00000123.TXT"
  n = 0;
  uint8_t i = 0;
  for (; name[i] && name[i] != '.'; i++) {
    if (name[i] < '0' || name[i] > '9') return false;
    n = n * 10 + (name[i] - '0');
  }
  return i == 8 && strcasecmp_P(name + 8, PSTR(".TXT")) == 0;
}

void FileQueue::path(uint32_t n, char* out, size_t len) const {
  snprintf_P(out, len, PSTR("%s/%08lu.TXT"), dir_, (unsigned long)n);
}

bool FileQueue::begin() {
  if (!SD.exists(dir_) && !SD.mkdir(dir_)) return false;
  File dir = SD.open(dir_);
  if (!dir) return false;
  bool any = false;
  uint32_t lo = 0, hi = 0;
  while (true) {
    File f = dir.openNextFile();
    if (!f) break;
    uint32_t n;
    if (!f.isDirectory() && parseQueueName(f.name(), n)) {
      if (!any || n < lo) lo = n;
      if (!any || n > hi) hi = n;
      any = true;
    }
    f.close();
  }
  dir.close();
  head_ = any ? lo : 0;
  tail_ = any ? hi + 1 : 0;   // số file chỉ dùng nội bộ, dùng lại từ 0 khi hàng đợi rỗng là an toàn
  return true;
}

// Đọc lại NGUYÊN VĂN file vừa ghi để XÁC NHẬN đã thật sự nằm trên thẻ, không chỉ "đã gọi close()".
// Lý do cần bước này: SdFile::close() có tự sync() (flush cache ra thẻ) TRƯỚC khi đóng — đã xem mã nguồn thư
// viện SD (utility/SdFile.cpp: "close(){ if(!sync())return false; ...}") — nhưng File::close() của Arduino SD
// là `void`, BỎ QUA kết quả sync() đó (không có cách nào qua API public biết sync() thành công hay không). Đọc
// lại là cách DUY NHẤT (với thư viện này) phát hiện được trường hợp sync() thất bại (rút thẻ/lỗi ghi giữa chừng).
static bool verifyWritten(const char* path, const char* body, size_t n) {
  File f = SD.open(path, FILE_READ);
  if (!f) return false;
  bool ok = f.size() == n;
  for (size_t i = 0; ok && i < n; i++) {
    int c = f.read();
    if (c < 0 || (char)c != body[i]) ok = false;
  }
  f.close();
  return ok;
}

bool FileQueue::enqueue(const char* body) {
  char p[24];
  path(tail_, p, sizeof p);
  if (SD.exists(p)) SD.remove(p);
  File f = SD.open(p, FILE_WRITE);
  if (!f) return false;
  size_t n = strlen(body);
  size_t w = f.write((const uint8_t*)body, n);
  f.close();   // tự sync() trước khi đóng — xem ghi chú ở verifyWritten()
  if (w != n) { SD.remove(p); return false; }
  if (!verifyWritten(p, body, n)) { SD.remove(p); return false; }   // sync() có thể đã âm thầm thất bại
  tail_++;
  return true;
}

bool FileQueue::peek(char* buf, size_t len) {
  char p[24];
  while (head_ < tail_) {
    path(head_, p, sizeof p);
    File f = SD.open(p, FILE_READ);
    if (!f) { head_++; continue; }                     // lỗ hổng (đã xoá) -> bỏ qua
    int n = f.read(buf, len - 1);
    f.close();
    if (n <= 0) { SD.remove(p); head_++; continue; }   // file rỗng do mất điện lúc ghi: không có dữ liệu để mất
    buf[n] = 0;
    return true;
  }
  head_ = tail_ = 0;
  return false;
}

void FileQueue::pop() {
  if (head_ >= tail_) return;
  char p[24];
  path(head_, p, sizeof p);
  SD.remove(p);
  head_++;
}

bool FileQueue::rotate(const char* body) {
  if (pending() < 2) return true;    // chỉ 1 phần tử: không cần xoay
  if (!enqueue(body)) return false;  // bản mới ở cuối ghi xong mới xoá bản đầu
  pop();
  return true;
}

namespace txq {

FileQueue main("/Q");
FileQueue bad("/BAD");
FileQueue recon("/R");

bool begin() {
  if (!SD.exists(SEQDIR) && !SD.mkdir(SEQDIR)) return false;
  if (!main.begin() || !bad.begin() || !recon.begin()) return false;
  LOGF("queue: %lu cho gui, %lu trong /BAD, %lu doi soat", (unsigned long)main.pending(), (unsigned long)bad.pending(),
       (unsigned long)recon.pending());
  return true;
}

bool moveHeadToBad(const char* body) {
  if (!bad.enqueue(body)) return false;   // SD lỗi: giữ nguyên ở /Q, thử lại sau
  main.pop();
  return true;
}

static void seqPath(uint8_t addr, char slot, char* out, size_t len) {
  snprintf_P(out, len, PSTR(SEQDIR "/P%02u%c.TXT"), addr, slot);
}

static bool readRecord(const char* path, PumpRecord& r) {
  File f = SD.open(path, FILE_READ);
  if (!f) return false;
  char line[140];
  int n = f.read(line, sizeof line - 1);
  f.close();
  if (n <= 0) return false;
  line[n] = 0;
  return parsePumpRecord(line, r);   // checksum sai (ghi dở) -> false
}

bool loadPumpRecord(uint8_t addr, PumpRecord& r) {
  char p[24];
  PumpRecord a{}, b{};
  seqPath(addr, 'A', p, sizeof p);
  bool okA = readRecord(p, a);
  seqPath(addr, 'B', p, sizeof p);
  bool okB = readRecord(p, b);
  return pickPumpRecord(okA, a, okB, b, r);
}

bool savePumpRecord(uint8_t addr, PumpRecord& r) {
  r.gen++;
  char line[140];
  size_t n = formatPumpRecord(line, sizeof line, r);
  if (n == 0) { r.gen--; return false; }
  char p[24];
  seqPath(addr, (r.gen & 1) ? 'B' : 'A', p, sizeof p);   // ghi đè bản CŨ, bản mới nhất còn nguyên
  SD.remove(p);
  File f = SD.open(p, FILE_WRITE);
  bool ok = false;
  if (f) {
    ok = f.write((const uint8_t*)line, n) == n;
    f.close();   // tự sync() trước khi đóng — xem ghi chú ở verifyWritten()
    if (ok) ok = verifyWritten(p, line, n);   // sync() có thể đã âm thầm thất bại
  }
  // Ghi lỗi -> lùi gen: lần sau ghi lại ĐÚNG ô này, không đè lên ô đang giữ bản mới nhất còn tốt.
  if (!ok) r.gen--;
  return ok;
}

}  // namespace txq
