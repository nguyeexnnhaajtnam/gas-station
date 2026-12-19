// Hàng đợi store-and-forward trên thẻ SD + bộ đếm seq theo trụ.
// Mỗi giao dịch = 1 file <dir>/NNNNNNNN.TXT (tên 8.3, số tăng dần) chứa đúng body JSON POST.
// Giao dịch được ghi SD TRƯỚC khi upload -> mất mạng/mất điện sau đó không mất sale.
//
// Hai hàng đợi:
//   txq::main (/Q)   — giao dịch mới, gửi ngay.
//   txq::bad  (/BAD) — giao dịch bị từ chối nhiều lần. KHÔNG BAO GIỜ xoá: thử lại định kỳ, xoay vòng,
//                      số lượng báo về server qua heartbeat (cảnh báo DEVICE_BADQ) + LED + Serial.
//   txq::recon (/R)  — biên bản đối soát lệch (MISMATCH/RESET) -> /api/v1/ingest/reconciliation.
#pragma once
#include <Arduino.h>
#include "fw_logic.h"   // PumpRecord


class FileQueue {
 public:
  explicit FileQueue(const char* dir) : dir_(dir) {}
  bool begin();                         // quét thư mục lấy head/tail (không cần file con trỏ)
  bool enqueue(const char* body);
  bool peek(char* buf, size_t len);     // đọc phần tử cũ nhất; false nếu rỗng
  void pop();                           // xoá phần tử cũ nhất
  bool rotate(const char* body);        // chuyển phần tử cũ nhất xuống cuối (để thử phần tử khác)
  uint32_t pending() const { return tail_ - head_; }

 private:
  void path(uint32_t n, char* out, size_t len) const;
  const char* dir_;
  uint32_t head_ = 0, tail_ = 0;        // [head, tail)
};

namespace txq {
  extern FileQueue main;
  extern FileQueue bad;
  extern FileQueue recon;
  bool begin();
  // Chuyển giao dịch đầu hàng đợi chính sang /BAD. Ghi bản ở /BAD xong mới xoá bản ở /Q -> không mất.
  bool moveHeadToBad(const char* body);

  // Ghi luân phiên 2 file /SEQ/PxxA.TXT, /SEQ/PxxB.TXT theo chẵn/lẻ gen -> mất điện giữa lúc ghi vẫn còn bản trước.
  // Bản ghi gồm seq/fp + cửa sổ đối soát (định dạng ở fw_logic: formatPumpRecord/parsePumpRecord).
  bool loadPumpRecord(uint8_t addr, PumpRecord& r);
  bool savePumpRecord(uint8_t addr, PumpRecord& r);   // tăng r.gen rồi ghi
}
