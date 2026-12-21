// Logic THUẦN của firmware (không đụng Serial/SD/Ethernet/RTC) — các module phần cứng gọi vào đây,
// unit test trên máy tính (firmware/test) gọi trực tiếp. Sửa hành vi ở đây = sửa hành vi firmware.
#pragma once
#include "pgm_compat.h"
#include "pump_protocol.h"
#include "clock_time.h"

uint32_t fnv1a(const char* data, size_t len, uint32_t h = 2166136261UL);

// ---------- Chuẩn hoá ----------
// Tên NL đi thẳng vào JSON. Chỉ giữ ASCII in được: file trên SD có thể là ANSI/TCVN3 (không phải UTF-8).
// '"' và '\' -> ' ' (không phải escape); ký tự điều khiển / ngoài ASCII -> '?'.
void sanitizeFuelName(char* s);
// Backend: volume tối đa 3 số lẻ -> làm tròn nửa lên (vd 6.0455 -> 6.046).
void roundVolume(uint32_t raw, uint8_t decimals, uint32_t& outRaw, uint8_t& outDecimals);
// Giá suy ra từ tiền/lít khi không đọc được lệnh 4 (làm tròn). 0 (= không xác định) nếu lít = 0 hoặc giá vượt uint32.
uint32_t derivePrice(const PumpTxn& t);

// ---------- Phát hiện giao dịch hoàn tất ----------
enum : uint8_t { PUMP_ST_UNKNOWN = 0, PUMP_ST_ACTIVE = 1, PUMP_ST_DONE = 2 };
// Cập nhật trạng thái trụ theo lần đọc mới; trả true nếu phải CHỐT giao dịch đang hiển thị.
// Chốt khi: trụ vừa chuyển sang xong (đang bơm -> xong), HOẶC lần đọc đầu sau boot (UNKNOWN) thấy xong
// với fingerprint khác giao dịch đã chốt cuối cùng. Tiền = 0 không bao giờ chốt (nhấc cò rồi gác, không bơm).
bool evaluateReading(uint8_t& lastState, bool hasRecord, uint32_t lastFp, const PumpTxn& t);

// ---------- Đọc-khi-SETTLED + đọc-kép xác nhận (§12.2) ----------
// Trụ vừa báo "xong" có thể còn hiện số CHƯA CHỐT (19980 rồi mới 20000). Mọi giá trị dùng để chốt (giao dịch,
// đồng hồ tổng) chỉ được nhận khi READ_CONFIRM_COUNT lần đọc LIÊN TIẾP cho kết quả giống hệt nhau.
// Đọc lại NGAY (không đợi vòng sau) để cửa sổ lỡ không rộng thêm. 1 = tắt xác nhận (hành vi 0.4.0).
// [cần confirm §7d] sau "xong" bao lâu số mới đứng -> chỉnh 2 hằng số này.
#ifndef READ_CONFIRM_COUNT
#define READ_CONFIRM_COUNT     2
#endif
#ifndef READ_CONFIRM_MAX_TRIES
#define READ_CONFIRM_MAX_TRIES 5     // quá số lần đọc mà số vẫn nhảy -> bỏ cuộc, lần quét sau thử lại
#endif
struct StableRead { uint32_t value; uint8_t same; uint8_t tries; };
enum class Stable : uint8_t { Confirmed, More, GaveUp };
void stableStart(StableRead& s);
// Nạp một lần đọc. Confirmed: `need` lần liên tiếp cùng giá trị. GaveUp: đã đọc maxTries lần mà chưa đứng.
Stable stableFeed(StableRead& s, uint32_t value, uint8_t need, uint8_t maxTries);
// Khoá so sánh một lần đọc giao dịch: fp (tiền+lít+dấu chấm+giờ) trộn thêm tiền/lít để tránh va chạm hash.
uint32_t txnKey(const PumpTxn& t);

// ---------- Seq / txid ----------
// Có bộ đếm -> +1. Chưa có (thẻ mới/format) -> số giây từ 2000 theo RTC (luôn lớn hơn mọi seq cũ vì mỗi trụ
// không bán >1 giao dịch/giây). RTC hỏng -> 1 (có thể trùng txid cũ; firmware log cảnh báo).
uint32_t nextSeq(bool hasRecord, uint32_t lastSeq, bool rtcOk, uint32_t rtcSecondsSince2000);
// "<stationCode>-<trụ 2 số>-<seq>"; trả số ký tự (giống snprintf), <0 hoặc >=len nếu không vừa.
int formatTxId(char* out, size_t len, const char* stationCode, uint8_t dispenser, uint32_t seq);

// ---------- Định dạng gửi backend (POST /api/v1/ingest/transaction) ----------
// finishedIso = "2026-12-04T20:30:00+07:00" hoặc nullptr (-> "finishedAt":null, backend dùng receivedAt).
// Trả độ dài body; 0 nếu không vừa buffer.
size_t buildTxnJson(char* out, size_t len, const char* stationCode, uint8_t dispenser, uint32_t seq,
                    const char* fuelName, uint32_t unitPrice, const PumpTxn& t, const char* finishedIso);
// Header HTTP/1.1 viết tay. Trả độ dài; 0 nếu không vừa buffer.
size_t buildRequestHeader(char* out, size_t len, const char* path, const char* host, uint16_t port,
                          const char* stationCode, const char* apiKey, size_t contentLength);

// ---------- Đối soát lớp 4: Σ lít đã chốt vs Δ đồng hồ tổng (CLAUDE.md §7b, review 2026-12-05) ----------
// Một "cửa sổ" mỗi trụ: mở bằng 1 lần đọc đồng hồ tổng lúc trụ rảnh, cộng dồn mọi giao dịch chốt sau đó,
// đóng bằng lần đọc kế tiếp. Cửa sổ LƯU TRÊN SD cùng seq (PumpRecord) -> sống qua reboot/mất điện:
// lít chạy qua đồng hồ lúc MASTER tắt hiện ra ở lần đóng đầu tiên sau boot (DOWNTIME_GAP).
#ifndef RECON_TOL_BASE_ML
#define RECON_TOL_BASE_ML      30    // [Unknown] ~ 2-3 vạch độ phân giải đồng hồ tổng (0,01 L)
#endif
#ifndef RECON_TOL_PER_SALE_ML
#define RECON_TOL_PER_SALE_ML  5     // [Unknown] sai số làm tròn lít mỗi giao dịch
#endif
#ifndef RECON_TOL_FORCED_ML
#define RECON_TOL_FORCED_ML    250   // đóng/mở cưỡng bức lúc đang bơm: lít chạy thêm giữa 2 lần đọc (~0,2 s)
#endif
#define RECON_SNAPSHOT_EVERY   4     // cửa sổ KHỚP thứ 4, 8, 12... vẫn gửi biên bản OK (mốc dương cho backend)
// [Verified §14 mục 5d/14.9]: đồng hồ tổng CHỈ lưu theo lít chẵn khi trụ mất điện -> tụt < 1 L lúc khởi động là
// BÌNH THƯỜNG (không phải mất tiền). Dùng để chọn MỨC LOG khi đồng hồ tụt (closeWindow/GapCheck ở poller.cpp):
// tụt < ngưỡng này -> coi là tròn số do mất điện, log nhẹ; tụt >= ngưỡng -> RESET thật, log biến cố. Cả 2 trường
// hợp đều KHÔNG tạo giao dịch bù (không đủ cơ sở suy ra đã bơm bao nhiêu trước khi tụt).
#ifndef RECON_MINOR_DROP_ML
#define RECON_MINOR_DROP_ML    1000  // 1 L
#endif
// [Verified 2026-12-20, dữ liệu thật]: màn hình trụ làm tròn 0,01 L nhưng đồng hồ tổng đo theo mL -> mỗi giao
// dịch chốt có vài mL sai số làm tròn, CỘNG DỒN trong cửa sổ (67,98 + 26,47 = 94,45 L hiển thị vs đồng hồ tổng
// 94,466 L -> lệch 16 mL / 2 giao dịch; 137,06 vs 137,061 -> lệch 1 mL / 1 giao dịch). Đây KHÔNG phải mất tiền,
// không được tạo giao dịch bù (và do đó không có Telegram, vì alert chỉ bắn khi có giao dịch gapFill thật).
// Ngưỡng = RECON_ROUNDING_ML_PER_SALE x (w.sales + 1) — cộng thêm 1 (không phải nhân thẳng w.sales) vì ngay cả
// w.sales=0 (gặp ';' trước khi chốt được giao dịch nào, hoặc cửa sổ "boot" chưa có sale nào) vẫn có sẵn MỘT giao
// dịch "nền" đang được đối soát (chính giao dịch/khoảng thời gian đang xét) mang sai số làm tròn y hệt mọi giao
// dịch khác — để ngưỡng = 0 ở đúng lúc sales=0 từng khiến vài mL nhiễu làm tròn (vd đồng hồ tổng lệch nhẹ ngay
// lúc boot, trước khi có giao dịch nào) sinh giao dịch bù vài trăm đồng + Telegram giả [sửa 2026-12-21, review
// v0.8.0 bổ sung]. Tính MỚI từ w.sales hiện có mỗi lần gọi (xem withinRoundingBudget) -> không có biến "dư tích
// luỹ" riêng nào mang sang cửa sổ sau: cửa sổ mới luôn mở lại bằng mốc đồng hồ tổng ĐỌC ĐƯỢC lúc đó (reconOpen
// gọi với startTotal=end, không phải startTotal cũ cộng phần dư bị bỏ qua) -> phần dư không tích luỹ qua nhiều
// cửa sổ thành bù giả.
#ifndef RECON_ROUNDING_ML_PER_SALE
#define RECON_ROUNDING_ML_PER_SALE 20   // mL/giao dịch
#endif

struct ReconWindow {
  bool open;
  bool forcedOpen;       // mở bằng đóng cưỡng bức (mốc đầu đã trừ ước lượng phần đang bơm)
  bool afterReboot;      // KHÔNG lưu: true khi cửa sổ khôi phục từ SD lúc boot
  uint32_t index;        // windowIndex: tăng dần, bền qua reboot -> khoá idempotent của biên bản
  uint32_t fromSec;      // giây từ 2000 lúc mở (0 = RTC hỏng)
  uint32_t startTotal;   // đơn vị 10^-TOTAL_DECIMALS lít
  uint32_t startCount;   // chỉ dùng khi PUMP_HAS_COUNTER
  uint32_t recordedMl;   // Σ lít các giao dịch đã chốt trong cửa sổ (mL)
  uint16_t sales;
};

// Giữ DẤU: MISSING = đồng hồ chạy NHIỀU hơn số đã ghi (thiếu data, nghi mất tiền — GẤP);
// EXCESS = ghi nhiều hơn đồng hồ (đếm dư); DOWNTIME_GAP = MISSING trong cửa sổ vắt qua lúc MASTER tắt;
// RESET = đồng hồ tụt (tổng ca? -> xem CLAUDE.md §7b mục 5, đây chỉ là tạm).
enum class ReconStatus : uint8_t { Ok, Missing, Excess, DowntimeGap, Reset };
struct ReconResult {
  ReconStatus status;
  uint32_t endTotal;
  uint32_t meterMl;      // Δ đồng hồ tổng (mL); 0 khi Reset
  int32_t diffMl;        // meterMl - recordedMl: >0 thiếu data, <0 dư
  int32_t counterDelta;  // -1 = không có số đếm
  bool forced;           // đóng cưỡng bức lúc trụ đang bơm
};

uint32_t volumeToMl(uint32_t raw, uint8_t decimals);   // làm tròn nửa lên
uint32_t mlToTotalUnits(uint32_t ml);                  // mL -> đơn vị đồng hồ tổng (làm tròn)
uint32_t totalMinus(uint32_t total, uint32_t units);   // trừ có quay vòng ở 10^TOTAL_LEN
// Mốc đóng CƯỠNG BỨC = đồng hồ tổng − lượng đang bơm. Hai số đọc ở 2 thời điểm, khác độ phân giải (lít của giao dịch
// vs 0,01 L của đồng hồ, làm tròn khác nhau) -> có thể hụt DƯỚI mốc đầu cửa sổ vài đơn vị khi trụ bơm rất chậm.
// Hụt trong dung sai đóng cưỡng bức -> kẹp về mốc đầu (không bơm thêm gì), thay vì báo RESET giả.
// Hụt nhiều hơn -> giữ nguyên để reconcile báo RESET thật. (Lỗi tìm ra bởi test/test_integration.cpp.)
uint32_t forcedCloseTotal(uint32_t total, uint32_t inProgressMl, bool windowOpen, uint32_t startTotal);
void reconOpen(ReconWindow& w, uint32_t index, uint32_t total, uint32_t count, uint32_t nowSec, bool forced);
void reconAddSale(ReconWindow& w, const PumpTxn& t);   // bỏ qua nếu cửa sổ chưa mở
uint32_t reconTolerance(const ReconWindow& w, bool forcedClose);
// endTotal < start: start gần đỉnh & end gần 0 -> quay vòng; còn lại -> Reset. Số đếm tăng hơn số giao dịch -> MISSING.
ReconResult reconcile(const ReconWindow& w, uint32_t endTotal, bool hasCount, uint32_t endCount, bool forcedClose);
// Có gửi biên bản lên server không: mọi kết quả lệch/reset; KHỚP thì cứ RECON_SNAPSHOT_EVERY cửa sổ gửi 1 lần.
bool reconShouldReport(const ReconWindow& w, const ReconResult& r);
// |diffMl| <= RECON_ROUNDING_ML_PER_SALE * (w.sales + 1) -> sai số làm tròn, không đủ để bù (gọi trước
// commitGapFill ở poller.cpp, cả nhánh "immediate" lẫn "boot"; không chặn việc gửi biên bản đối soát bình
// thường). +1 để sales=0 vẫn có một ngăn làm tròn cơ bản, không phải ngưỡng 0.
bool withinRoundingBudget(const ReconWindow& w, int32_t diffMl);
const char* reconStatusName(ReconStatus s);
// Body POST /api/v1/ingest/reconciliation. reconId = <station>-<trụ>-W<windowIndex> (idempotent, không phụ thuộc số liệu).
size_t buildReconJson(char* out, size_t len, const char* stationCode, uint8_t dispenser, const ReconWindow& w,
                      const ReconResult& r, uint32_t nowSec);

// ---------- Giao dịch BÙ (lớp 2-3): gặp x2 không đọc được số (';'), hoặc đồng hồ tổng vẫn lệch ngay sau khi
// chốt bình thường (double-miss) -> bù NGAY bằng chênh lệch đồng hồ tổng, KHÔNG chờ cửa sổ đối soát 15 phút
// đóng (CLAUDE.md §14 mục 11.2/14.10). Giá suy từ lần đọc "đang bơm" (status[1]='8') gần nhất còn nhớ được —
// ảnh chụp đó đi kèm làm METADATA của CHÍNH giao dịch bù (không tạo giao dịch riêng, xem buildGapTxnJson).
// gapMl phải là kết quả reconcile() Missing/DowntimeGap với diffMl > 0 — gọi ở poller.cpp, KHÔNG gọi khi Reset
// (đồng hồ tụt: có thể mất điện/lỗi khác, không đủ cơ sở suy ra lượng đã bơm — chỉ ghi sự kiện, không bù).
// price (đ/L) do người gọi tự suy: từ ảnh chụp "đang bơm" cuối (derivePrice(last18)) khi có, hoặc từ giá đọc
// được lúc khởi động (lệnh 4) khi chưa từng thấy trụ đang bơm trong phiên này (gap phát hiện ngay lúc boot,
// trước khi có last18 nào — CLAUDE.md §14 mục 12). false nếu gapMl = 0 hoặc price = 0 (không đủ dữ liệu).
bool buildGapTxn(uint32_t gapMl, uint32_t price, PumpTxn& gap);
// JSON gửi backend cho giao dịch bù — cùng field như buildTxnJson + "gapFill":true, "gapReason" ("wiped" | "boot"
// | ...) và, nếu có ảnh chụp "đang bơm" cuối (last18 != nullptr), thêm metadata lần đọc đó. Backend HIỆN CHƯA
// đọc/lưu riêng các field thêm này (bị bỏ qua, không gây lỗi — forward-compatible); muốn hiện trên UI/DB cần
// một migration backend riêng, CHƯA làm ở đợt này.
size_t buildGapTxnJson(char* out, size_t len, const char* stationCode, uint8_t dispenser, uint32_t seq,
                       const char* fuelName, uint32_t unitPrice, const PumpTxn& gap, const char* reason,
                       const PumpTxn* last18, const char* finishedIso);

// ---------- Bản ghi bền mỗi trụ trên SD (/SEQ/PxxA|B.TXT) ----------
struct PumpRecord {
  uint32_t seq;          // pumpCode cuối cùng đã chốt
  uint32_t fp;           // fingerprint giao dịch đó
  uint32_t gen;          // số lần ghi: A/B chọn theo chẵn/lẻ gen, đọc lấy gen lớn hơn
  ReconWindow win;       // cửa sổ đối soát (afterReboot không lưu)
};
// "seq fp gen flags index fromSec startTotal startCount recordedMl sales check\n"; 0 nếu không vừa.
size_t formatPumpRecord(char* out, size_t len, const PumpRecord& r);
// Đọc cả định dạng cũ "seq fp check" (firmware 0.2/0.3) -> chưa có cửa sổ. false nếu hỏng/ghi dở.
bool parsePumpRecord(const char* line, PumpRecord& r);
// Chọn bản mới hơn giữa A và B.
bool pickPumpRecord(bool okA, const PumpRecord& a, bool okB, const PumpRecord& b, PumpRecord& out);

// ---------- Đọc phản hồi ----------
int parseHttpStatus(const char* statusLine);   // "HTTP/1.1 200 " -> 200; không đọc được -> 0
enum class HttpOutcome : uint8_t { Success, AuthFailed, Rejected, Retry };
// 2xx Success | 401/403 AuthFailed | 4xx khác (trừ 408/429) Rejected | còn lại (0, 5xx, 408, 429) Retry
HttpOutcome classifyHttpStatus(int status);
