// Điều khiển phần cứng GIẢ từ test tích hợp: đồng hồ, log Serial, RTC DS1307, thẻ SD (thư mục tạm),
// trụ bơm giả trên bus RS485 (có kịch bản), backend HTTP giả (idempotent theo deviceTxId như backend thật).
#pragma once
#include <Arduino.h>
#include <deque>
#include <set>
#include <string>
#include <vector>

namespace fake {

// ---------- đồng hồ ----------
void setMillis(uint32_t ms);
void advance(uint32_t ms);

// ---------- log (Serial) ----------
extern std::vector<std::string> logLines;
extern bool echoLog;                       // in log ra stdout ngay (env SEENGATE_IT_VERBOSE=1)
int logCount(const char* needle);          // số dòng chứa needle
void dumpLog(size_t lastN);

// ---------- RTC DS1307 ----------
extern bool rtcPresent;
void rtcSetNow(uint32_t secondsSince2000);  // đồng hồ RTC chạy theo millis() từ mốc này
uint32_t rtcNow();

// ---------- thẻ SD ----------
void sdMount(const std::string& hostRoot);  // "/" của thẻ = thư mục này trên máy
std::string sdHostPath(const std::string& cardPath);
bool sdWriteFile(const std::string& cardPath, const std::string& content);   // test tự dựng file trên thẻ
bool sdReadFile(const std::string& cardPath, std::string& out);
std::vector<std::string> sdList(const std::string& cardDir);                   // tên file (không gồm thư mục)
extern std::string sdFailWritePrefix;      // mở-để-ghi đường dẫn bắt đầu bằng chuỗi này -> lỗi (SD hỏng)
// Mô phỏng sync() "thành công" (close() không báo lỗi) nhưng dữ liệu trên thẻ thực ra SAI/THIẾU — đúng khoảng
// trống mà File::close() (void, không trả lỗi) để lại. Tiêu thụ đúng 1 lần ghi FILE_WRITE kế tiếp rồi tự tắt.
extern bool sdCorruptNextWrite;

// ---------- trụ bơm giả ----------
struct Pump {
  bool present = true;
  uint32_t price = 20000;          // VND/L
  uint32_t rateMlPerS = 500;       // tốc độ bơm khi đang bơm
  bool active = false;
  uint32_t startedAt = 0;
  uint32_t doneVolMl = 0, doneAmount = 0;
  uint32_t totalMl = 123456780;    // đồng hồ tổng (mL) — lệnh 7 trả THẲNG đơn vị này ([Verified] CLAUDE.md §14)
  std::deque<std::string> script[128];   // phản hồi soạn sẵn theo lệnh (ưu tiên hơn mô hình). "!TIMEOUT" = im lặng

  uint32_t currentVolMl() const;
  void start();                    // nhấc cò: đang bơm, số về 0
  void finish();                   // gác cò: chốt lượng hiện tại, đồng hồ tổng + số đếm tăng
  void finishWith(uint32_t volMl); // gác cò với lượng cho trước
  void hiddenSale(uint32_t volMl); // lần bơm MASTER không thấy (giữa 2 lần poll): chỉ đồng hồ tổng + số đếm đổi
};
Pump& pump(uint8_t addr);
extern uint32_t busBytesDropped;            // byte MASTER gửi khi DE đang ở chiều NGHE (= sai chiều DE)
extern uint32_t busRequests;               // tổng số khung MASTER đã gửi lên bus
extern uint32_t busRequestsByCmd[128];

// ---------- backend giả ----------
struct Post {
  std::string path, body, txid, apiKey, contentType;
  uint32_t at;
};
struct Server {
  bool up = true;                  // false: connect() thất bại (sau khi chặn đúng connection timeout)
  int status = 200;
  int dropResponses = 0;           // N request kế tiếp: server XỬ LÝ xong nhưng mất phản hồi (đứt kết nối)
  std::vector<Post> posts;         // mọi request nhận được (kể cả gửi lại)
  std::set<std::string> storedTx;  // deviceTxId đã lưu (trùng = bỏ qua, như backend thật)
  std::vector<std::string> recon;  // body biên bản đối soát đã lưu (unique theo reconId)
  std::set<std::string> reconIds;
  size_t count(const char* pathSuffix) const;
};
Server& server();

// Trường JSON đơn giản (chuỗi hoặc số) — đủ cho body firmware sinh ra.
std::string jsonField(const std::string& body, const char* key);

}  // namespace fake
