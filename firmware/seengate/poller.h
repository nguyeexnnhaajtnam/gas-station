// Vòng poll round-robin các trụ qua RS485, phát hiện giao dịch HOÀN TẤT và đưa vào hàng đợi SD.
#pragma once
#include <Arduino.h>

#define POLL_ROUND_MS       300   // khoảng cách giữa hai vòng quét toàn bộ trụ
#define PUMP_GAP_MS         5     // nghỉ giữa hai khung trên bus
#define PUMP_OFFLINE_FAILS  5     // số lần không trả lời liên tiếp để coi là offline (chỉ để log/status)

// Đối soát lớp 4 (CLAUDE.md §7b): mỗi trụ, lúc rảnh, đọc đồng hồ tổng (lệnh 6) định kỳ và so với Σ lít đã chốt.
// Cửa sổ lưu trên SD cùng seq (sống qua reboot/mất điện).
#define RECON_INTERVAL_MS     900000UL  // 15 phút / cửa sổ
#define RECON_RETRY_MS        60000UL   // chưa mở được cửa sổ (trụ không trả lệnh 6) -> thử lại sau 1 phút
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
}
