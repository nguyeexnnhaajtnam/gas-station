// Vòng poll round-robin các trụ qua RS485, phát hiện giao dịch HOÀN TẤT và đưa vào hàng đợi SD.
#pragma once
#include <Arduino.h>

#define POLL_ROUND_MS       300   // khoảng cách giữa hai vòng quét toàn bộ trụ
#define PUMP_GAP_MS         5     // nghỉ giữa hai khung trên bus
#define PUMP_OFFLINE_FAILS  5     // số lần không trả lời liên tiếp để coi là offline (chỉ để log/status)
// Địa chỉ offline: KHÔNG hỏi mỗi vòng (300ms) nữa — chỉ hỏi lại mỗi vài giây, đỡ tốn thời gian quét cho trụ
// không tồn tại (CLAUDE.md §14 mục 11.5c). Trụ còn tốt (fails < ngưỡng) vẫn hỏi mỗi vòng như cũ.
#define OFFLINE_RETRY_MS    3000UL
// [Verified §14 mục 1] "tối đa 8 trụ, địa chỉ 1-8" trên 1 bus — vali demo chỉ cho thấy ĐÚNG 8 địa chỉ được
// master gốc quét; KHÔNG rõ đây là giới hạn cứng của giao thức hay chỉ là cấu hình của máy demo (SD dump khác
// từng thấy MAXSLAVE=16, CLAUDE.md §5). Không ép cứng ở đây (SOCOT.TXT > 8 vẫn chạy được, MAX_PUMPS=16 trong
// config.h không đổi) — chỉ cảnh báo lúc boot nếu pumpCount > 8, xem seengate.ino.
#define PUMP_COUNT_SOFT_MAX 8

// Đối soát lớp 4 (CLAUDE.md §7b): mỗi trụ, lúc rảnh, đọc đồng hồ tổng (lệnh 7 — [Verified §14], KHÔNG phải lệnh 6
// như giả thuyết cũ) định kỳ và so với Σ lít đã chốt. Cửa sổ lưu trên SD cùng seq (sống qua reboot/mất điện).
#define RECON_INTERVAL_MS     900000UL  // 15 phút / cửa sổ
#define RECON_RETRY_MS        60000UL   // chưa mở được cửa sổ (trụ không trả lệnh 7) -> thử lại sau 1 phút
#define RECON_MAX_EXTENSION_MS 900000UL  // trụ bận liên tục: quá hạn thêm 15 phút -> đóng cưỡng bức lúc đang bơm
// Dung sai: RECON_TOL_* trong fw_logic.h

namespace poller {
  void begin();
  void tick();
  void printStatus();
  uint8_t onlineCount();   // số trụ đang trả lời
  uint32_t reconOkCount();        // số cửa sổ đối soát khớp kể từ boot
  uint32_t unsettledCommitCount();  // chốt không kịp đọc-kép xác nhận (trụ bơm lần mới ngay sau "xong")
  uint32_t reconMismatchCount();  // số biên bản lệch/reset đã ghi vào /R kể từ boot
  uint32_t gapFillTxnCount();     // số giao dịch BÙ đã tạo (phát hiện ngay sau x2, không đợi 15 phút) kể từ boot
}
