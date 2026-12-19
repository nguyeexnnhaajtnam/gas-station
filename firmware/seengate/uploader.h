// Gửi lên backend qua W5500 (HTTP thường, viết tay). Thứ tự ưu tiên mỗi lượt:
//   1. heartbeat (định kỳ)  2. hàng đợi chính /Q  3. biên bản đối soát /R  4. hàng đợi /BAD (thử lại chậm, xoay vòng)
// Quy tắc với giao dịch:
//   2xx            -> đã an toàn ở server (backend chuẩn hoá hoặc tự cách ly) -> xoá khỏi SD
//   401/403        -> sai DEVICE.TXT: giữ nguyên, chờ lâu
//   4xx khác       -> thử lại; sau UPLOAD_MAX_REJECTS lần liên tiếp -> chuyển sang /BAD (KHÔNG xoá)
//   lỗi mạng / 5xx -> giữ nguyên, backoff tăng dần
#pragma once
#include <Arduino.h>

#define UPLOAD_CONNECT_TIMEOUT_MS  1500
#define UPLOAD_RESPONSE_TIMEOUT_MS 3000
#define UPLOAD_BACKOFF_MIN_MS      2000
#define UPLOAD_BACKOFF_MAX_MS      60000UL
#define UPLOAD_AUTH_RETRY_MS       60000UL     // 401: không spam server
#define UPLOAD_MAX_REJECTS         3           // 4xx liên tiếp cho cùng giao dịch trước khi chuyển /BAD
#define BAD_RETRY_MS               900000UL    // 15 phút thử lại 1 giao dịch trong /BAD
#define HEARTBEAT_MS               300000UL    // 5 phút (backend báo OFFLINE sau 15 phút im lặng)
#define HEARTBEAT_RETRY_MS         60000UL

namespace uploader {
  // fn ghi JSON heartbeat vào buf, trả độ dài (0 = bỏ qua)
  typedef size_t (*HeartbeatBuilder)(char* buf, size_t len);
  void begin(HeartbeatBuilder builder);
  void tick(bool networkReady);   // non-blocking trừ bước connect (<= UPLOAD_CONNECT_TIMEOUT_MS)
  void retryBadNow();             // lệnh Serial "R": thử lại /BAD ngay
  int lastStatus();               // HTTP status lần gần nhất (0 = lỗi mạng/timeout, -1 = chưa gửi)
  uint32_t sentCount();
  uint32_t movedToBadCount();     // số giao dịch đã chuyển sang /BAD kể từ khi boot
}
