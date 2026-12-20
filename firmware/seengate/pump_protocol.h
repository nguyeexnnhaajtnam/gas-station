// GIAO THỨC đọc chip trụ qua RS485 — phần thuần (không đụng Serial), test được trên máy tính.
// [Verified bằng bắt gói thật 2026-12-19] nghe bus RS485 trong vali demo (master gốc SEENGATE + 1 trụ thật),
// đối chiếu từng gói với màn hình trụ. Chi tiết suy luận + câu hỏi còn mở: CLAUDE.md §14.
// Simulator (firmware/pump_sim) có bản sao các hằng số này: sửa ở đây thì sửa cả bên đó.
#pragma once
#include "pgm_compat.h"

// ===================== PROTOCOL — [Verified] bắt gói 2026-12-19 =====================
#ifndef PUMP_BAUD
#define PUMP_BAUD 115200             // [Verified] không phải 9600
#endif
#ifndef PUMP_ADDR_WIDTH
#define PUMP_ADDR_WIDTH 1            // [Verified] "<13S0>" = trụ 1, lệnh 3 — KHÔNG đệm 0 (từng giả định "<013>")
#endif
// [Unknown] trụ địa chỉ >= 10 (trạm > 9 trụ) đánh địa chỉ thế nào — formatAddr tự chuyển sang 2 chữ số, suy đoán
// đối xứng với chiều hỏi; CHƯA có gói thật để xác nhận (CLAUDE.md §14, mục còn mở).
#define CMD_READ_TXN    '3'
#define CMD_READ_PRICE  '4'

// Mọi câu hỏi của master đều có hậu tố "S<digit>" — [Verified]. Lệnh 3: digit = CHỮ SỐ TRẠNG THÁI đang "chờ xác
// nhận" của trụ đó (xem ackDigitFor) — [Inference mạnh, suy từ nhiều chuỗi log độc lập, §14]; mặc định '0' lúc
// quét bình thường. Lệnh 4/7: master gửi '0' — ý nghĩa S<n> ở 2 lệnh này của master GỐC vẫn [Unknown] (có thể chỉ
// là bookkeeping riêng của master gốc, không phải điều kiện trụ cần để trả lời đúng).
#define QUERY_ACK_DEFAULT '0'

// Lệnh 3 trả lời: < addr[1] tien[8] lit[8] trangThai[2] >  — [Verified], KHÔNG có dauCham/thoiGian như giả thuyết
// cũ (bản ghi nhầm theo source 2022 Slave_ESP, giao thức đó KHÔNG chạy qua RS485 — xem CLAUDE.md §4 cũ).
// tien/lit: 8 ký tự SỐ ĐẢO NGƯỢC (hàng đơn vị đứng TRƯỚC) — vị trí nào không có chữ số thì để ':' (mã ASCII ngay
// sau '9') thay vì '0' — "ô trống". decode8()/parseTxn coi ';' (hoặc bất kỳ ký tự lạ nào) ở 2 ô này là KHUNG HỎNG:
// trụ dùng ';' khi giao dịch vừa hiển thị bị XOÁ vì giao dịch mới bắt đầu trước khi master kịp xác nhận (§14 mục
// 5c/5e) — "không có số hợp lệ", không suy ra số từ khung đó (khác với rebuild từ lần đọc "đang bơm" cuối, việc
// đó CHƯA làm — xem CLAUDE.md §7b "Lớp 2-3 CHƯA CÓ").
#define TXN_ADDR_LEN      1          // đã bị PumpBus bỏ qua (xem addrLen_ trong rs485_pump.h) — liệt kê để rõ bố cục
#define TXN_AMOUNT_OFF    0
#define TXN_AMOUNT_LEN    8
#define TXN_VOLUME_OFF    8
#define TXN_VOLUME_LEN    8
#define TXN_VOLUME_DECIMALS 2        // [Verified] "Lít có 2 chữ số thập phân" — CỐ ĐỊNH, không còn dauCham thay đổi
#define TXN_STATUS_OFF    16
// [Verified] 2 chữ số: status[1] = mã trạng thái thật. status[0] = cờ CHƯA RÕ GIÁ TRỊ nhưng ĐÃ rõ TÊN: đúng vị trí
// byte "daucham" (dấu chấm) trong source 2022 Slave_ESP (CLAUDE.md §4 cũ/§14 mục 6b) — tên biến đó, ở giao thức
// CŨ (WiFi, không qua RS485), từng có nghĩa "số chữ số thập phân của lít". Giao thức THẬT đã CỐ ĐỊNH lít 2 số lẻ
// (TXN_VOLUME_DECIMALS) nên status[0] không còn mang nghĩa đó nữa — chỉ là CÙNG VỊ TRÍ BYTE, ý nghĩa thật vẫn
// [Unknown], xem CLAUDE.md §14 mục 11.
#define TXN_STATUS_LEN    2
#define TXN_MIN_LEN       (TXN_VOLUME_OFF + TXN_VOLUME_LEN + TXN_STATUS_LEN)   // 18, SAU khi đã bỏ addr
// Mã status[1] đã quan sát — [Inference từ nhiều lần bơm + 1 lần đổi giá, §14 mục 3]:
//   '8' đang bơm · '2' vừa xong (CHỐT ở đây — tiền/lít vẫn là số giao dịch vừa hoàn tất) · '0' nghỉ (đã xoá về 0)
//   '7' nhấc vòi / xin bơm [Inference] · '9' vừa đổi giá
#define TXN_STATUS_PUMPING '8'
#define TXN_STATUS_DONE    '2'       // commit khi status[1] CHUYỂN sang giá trị này (đang bơm -> xong)
#define TXN_STATUS_NOZZLE_UP '7'     // [Inference] — cần confirm (CLAUDE.md §14 mục 7)
#define TXN_STATUS_PRICE_CHANGED '9'

// Lệnh 4: < addr[1] gia[5] S<digit> >  — [Verified]. Thứ tự BÌNH THƯỜNG (không đảo), không có ':'.
#define PRICE_OFF       0
#define PRICE_LEN       5

// ---- Đồng hồ tổng: lệnh 7 (KHÔNG PHẢI lệnh 6 như giả thuyết cũ) — [Verified §14 mục 5] ----
// Dùng cho đối soát lớp 4: Σ lít các giao dịch đã chốt phải = Δ đồng hồ tổng.
#ifndef PUMP_HAS_TOTALIZER
#define PUMP_HAS_TOTALIZER 1
#endif
#define CMD_READ_TOTAL  '7'          // [Verified] đổi từ '6': lệnh 7 = đồng hồ tổng LÍT (9 chữ số, đơn vị mL)
// Lệnh 6: CHƯA thấy trong log bắt gói — [Unknown] hoàn toàn, không dùng tới khi chưa capture thêm.
#define CMD_UNKNOWN_6   '6'
#define TOTAL_OFF       0
#define TOTAL_LEN       9
// [Verified] "158300000" = 158.300,000 L -> đơn vị trả về CHÍNH LÀ mL (độ phân giải 1 mL). TOTAL_DECIMALS biểu
// diễn "số lẻ lít" của đơn vị total, nên = 3 (10^-3 L = 1 mL) làm mlToTotalUnits()/volumeToMl() thành phép đồng nhất.
#define TOTAL_DECIMALS  3
// Không có lệnh "số đếm" nào được xác nhận: lệnh 7 (giả thuyết cũ) THỰC RA là đồng hồ tổng, không phải số đếm.
// Giữ hạ tầng PUMP_HAS_COUNTER (dùng lại được nếu sau này tìm ra lệnh số đếm thật) nhưng KHOÁ CMD rỗng để không
// bao giờ vô tình trùng với CMD_READ_TOTAL nếu ai đó bật nhầm cờ này lên.
#ifndef PUMP_HAS_COUNTER
#define PUMP_HAS_COUNTER 0           // [Unknown] chưa biết có lệnh số đếm riêng không — để TẮT tới khi capture thêm
#endif
#define CMD_READ_COUNT  '\0'         // [Unknown] KHÔNG dùng '7' (đã là totalizer) — chưa có ứng viên nào khác
#define COUNT_OFF       0
#define COUNT_LEN       9
#define PUMP_FRAME_MAX  48

// Whitelist lệnh MASTER được phép GỬI — chỉ đọc (3/4/7). Cấm tuyệt đối 2/8/9 (ghi giá/ghi tổng ca/ghi giờ theo
// source 2022, CLAUDE.md §4 cũ + §14 mục 11.6): capture 2026-12-19 chỉ nghe thụ động, CHƯA thử gửi lệnh ghi nào,
// và master mới không có lý do nghiệp vụ nào để ghi vào trụ. `isSendableCmd()` là tuyến phòng thủ cuối trước khi
// PumpBus::request() đẩy byte ra bus — xem rs485_pump.cpp.
inline bool isSendableCmd(char cmd) { return cmd == CMD_READ_TXN || cmd == CMD_READ_PRICE || cmd == CMD_READ_TOTAL; }
// ==================================================================

struct PumpTxn {
  uint32_t amount;       // tiền (VND), KHÔNG có số lẻ
  uint32_t volumeRaw;    // lít dạng số nguyên, chia 10^decimals (decimals luôn = TXN_VOLUME_DECIMALS = 2)
  uint8_t decimals;
  bool done;             // status[1] == TXN_STATUS_DONE
  char status[TXN_STATUS_LEN + 1];   // 2 ký tự thô: status[0] cờ [Unknown], status[1] mã trạng thái
  uint32_t fp;           // fingerprint (tiền+lít) — chống ghi trùng sau reboot. KHÔNG còn trường giờ để trộn vào
                          // (khung thật không có thoiGian) -> 2 lần bơm cùng tiền+lít y hệt nhau sẽ cùng fp; chấp
                          // nhận được vì evaluateReading() chỉ dùng fp để lọc "giao dịch y hệt lần chốt trước lúc
                          // boot", không phải khoá chống trùng trong một phiên chạy liên tục.
};

// Gom từng byte nhận được thành khung "<...>". Rác ngoài khung bị bỏ; '<' giữa chừng = bắt đầu lại khung mới.
class FrameReader {
 public:
  enum class Feed : uint8_t { More, Frame, Overflow };
  void reset() { len_ = 0; inFrame_ = false; buf_[0] = 0; }
  Feed feed(char c);
  const char* data() const { return buf_; }        // nội dung giữa '<' và '>' (đã kết thúc bằng 0)
  uint8_t length() const { return len_; }

 private:
  char buf_[PUMP_FRAME_MAX + 1] = {0};
  uint8_t len_ = 0;
  bool inFrame_ = false;
};

uint8_t formatAddr(uint8_t addr, char* out);       // ghi địa chỉ theo PUMP_ADDR_WIDTH, trả số ký tự
bool parseTxn(const char* p, uint8_t len, PumpTxn& out);
bool parsePrice(const char* p, uint8_t len, uint32_t& price);
bool parseTotalizer(const char* p, uint8_t len, uint32_t& total);   // đơn vị 10^-TOTAL_DECIMALS lít (= mL)
bool parseCounter(const char* p, uint8_t len, uint32_t& count);
void formatScaled(uint32_t raw, uint8_t decimals, char* out, size_t len);  // 5581,3 -> "5.581"
// Chữ số master nên gửi trong "S<digit>" của câu hỏi lệnh 3 KẾ TIẾP cho trụ này, dựa trên status[1] lần đọc gần
// nhất: '2'/'7'/'9' (đang chờ ack) -> lặp lại chính nó; còn lại -> QUERY_ACK_DEFAULT. [Inference mạnh, §14].
char ackDigitFor(const PumpTxn& t);
// Đọc 2 ký tự trạng thái (status[0], status[1]) bất kể tiền/lít có hợp lệ hay không — dùng để phát hiện khung
// "x2 có ';'" (giao dịch vừa hiển thị bị xoá, §14 mục 5c/5e/11.2): parseTxn() đã từ chối cả khung khi tiền/lít
// hỏng nên không còn cách nào khác biết trụ vừa báo "xong" hay không. out cần >= 3 byte.
bool peekStatus(const char* p, uint8_t len, char* out);
