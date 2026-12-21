#include "poller.h"
#include "config.h"
#include "rs485_pump.h"
#include "rtc_clock.h"
#include "txqueue.h"
#include "log.h"

namespace {
enum class Phase : uint8_t { BootPrice, BootTotal, Idle, WaitTxn, ConfirmTxn, WaitPrice, GapCheck, WaitTotal, WaitCount };

struct PumpSlot {
  uint8_t last;        // trạng thái lần đọc trước (ST_*)
  uint8_t fails;
  bool hasRecord;      // đã có seq/fp (từ SD hoặc đã chốt từ lúc boot)
  PumpRecord rec;      // seq/fp + cửa sổ đối soát. RAM là nguồn chuẩn sau khi boot; SD để sống qua reboot
  uint32_t reconAt;    // millis lần đọc đồng hồ tổng gần nhất (lịch đóng cửa sổ ĐỊNH KỲ — GapCheck không đụng vào)
  uint32_t lastPollAt; // millis lần hỏi lệnh 3 gần nhất — để giãn nhịp hỏi địa chỉ offline (§11.5c)
  char ackDigit;       // "S<digit>" cho câu hỏi lệnh 3 KẾ TIẾP — xem ackDigitFor() (pump_protocol.h, [Inference §14])
  PumpTxn last18;      // ảnh chụp lần đọc "đang bơm" (status[1]='8') hợp lệ gần nhất — metadata cho giao dịch bù
  bool has18;
  uint32_t bootPrice;  // giá đọc lúc khởi động (BootPrice) — nguồn giá DỰ PHÒNG cho giao dịch bù khi chưa có last18
};

PumpSlot slots[MAX_PUMPS + 1];
PumpBus bus;
Phase phase = Phase::Idle;
uint8_t addr = 0;           // 0 = giữa hai vòng
uint8_t bootAddr = 1;
uint32_t roundStart = 0;
uint32_t lastFrameEnd = 0;
PumpTxn pending;
uint32_t pendingTotal = 0;
bool pendingForced = false;
uint32_t inProgressMl = 0;  // lít đang bơm (chưa chốt) của trụ vừa đọc — dùng khi đóng cưỡng bức
uint32_t reconOk = 0, reconBad = 0;
uint32_t gapFillCount = 0;
StableRead confirm;          // đọc-kép xác nhận (giao dịch sắp chốt / đồng hồ tổng) của trụ đang xử lý
uint8_t prevLast = PUMP_ST_UNKNOWN;   // trạng thái trụ TRƯỚC lần đọc "xong" — trả lại nếu xác nhận thất bại
uint32_t unsettledCommits = 0;        // chốt mà không kịp xác nhận (trụ bơm lần mới ngay) — chỉ để theo dõi
char json[448];   // xấu nhất: giao dịch 252 B, biên bản đối soát 411 B (code 16 ký tự, mọi số tối đa) — test_logic.cpp

void next() {
  addr = (addr >= g_config.pumpCount) ? 0 : addr + 1;
  phase = Phase::Idle;
}

void markResult(uint8_t a, bool ok) {
  PumpSlot& s = slots[a];
  if (ok) {
    if (s.fails >= PUMP_OFFLINE_FAILS) LOGF("tru %02u: online lai", a);
    s.fails = 0;
  } else if (s.fails < 255 && ++s.fails == PUMP_OFFLINE_FAILS) {
    LOGF("tru %02u: khong tra loi (offline)", a);
  }
}

// Logic chốt / seq / JSON nằm ở fw_logic.* (test trên máy tính: firmware/test).
bool shouldCommit(uint8_t a, const PumpTxn& t) {
  PumpSlot& s = slots[a];
  return evaluateReading(s.last, s.hasRecord, s.rec.fp, t);
}

// Cập nhật "S<digit>" cho lần hỏi lệnh 3 KẾ TIẾP. status[1] == DONE ('2') là trường hợp đặc biệt: CHỈ ack sau
// khi giao dịch đã ghi SD xong (gọi riêng từ commit()/GapCheck) — ack sớm mà SD hỏng thì nếu reboot giữa chừng,
// trụ có thể đã bỏ cờ "2" trước khi ta chắc chắn đã lưu được (CLAUDE.md §14 mục 11.5a). Trạng thái khác (0/7/8/9)
// không giữ dữ liệu tiền cần ghi bền -> ack ngay, không cần đợi gì.
void ackIfNotPendingCommit(uint8_t a, const PumpTxn& t) {
  if (t.status[1] == TXN_STATUS_DONE) return;
  char next = ackDigitFor(t);
  // Log raw lúc CHUYỂN sang ack đặc biệt (7/9) — capture 2026-12-19 chưa bắt được log nào quanh lúc đổi giá
  // (x9) đọc lệnh 7 ("Total+9", CLAUDE.md §14 mục 11.2/14.12 mục 5) -> ghi lại đây để đợt capture sau đối chiếu.
  if (next != QUERY_ACK_DEFAULT && next != slots[a].ackDigit)
    LOGF("tru %02u: ack chuyen sang S%c (trangThai=%s tien=%lu lit_raw=%lu) - raw de doi chieu capture sau",
         a, next, t.status, (unsigned long)t.amount, (unsigned long)t.volumeRaw);
  slots[a].ackDigit = next;
}

uint32_t seqFor(PumpSlot& s) {
  ClockTime ct;
  bool rtcOk = !s.hasRecord && rtc::read(ct);
  if (!s.hasRecord && !rtcOk) LOGF("CANH BAO: RTC khong hop le, seq bat dau tu 1 (co the trung txid cu)");
  return nextSeq(s.hasRecord, s.rec.seq, rtcOk, rtcOk ? rtc::secondsSince2000(ct) : 0);
}

bool readIso(char* out, size_t len) {
  ClockTime ct;
  if (!rtc::read(ct)) return false;
  rtc::formatIso(ct, out, len);
  return true;
}

// Trả false khi KHÔNG chốt được (JSON quá dài / SD lỗi) — poller.tick() dựa vào đây để KHÔNG chạy GapCheck ngay
// sau đó: giao dịch này sẽ tự thử lại bình thường ở vòng quét sau (s.last đã về UNKNOWN); nếu GapCheck vẫn chạy,
// nó sẽ thấy đồng hồ tổng đi trước recordedMl đúng bằng giao dịch NÀY (chưa kịp cộng vào) và BÙ NHẦM — tạo ra 2
// giao dịch cho cùng 1 lần bơm (1 bù + 1 chốt lại bình thường ở vòng sau) thay vì chỉ 1. Lỗi tìm ra bởi
// test/test_integration.cpp (silent_sd_corruption_detected_by_readback_not_acked_early).
bool commit(uint8_t a, const PumpTxn& t, uint32_t price) {
  PumpSlot& s = slots[a];
  uint32_t seq = seqFor(s);
  if (price == 0) price = derivePrice(t);

  char finished[32];
  bool timeOk = readIso(finished, sizeof finished);   // không có giờ -> null, backend dùng receivedAt
  if (buildTxnJson(json, sizeof json, g_config.stationCode, a, seq, g_config.fuel[a], price, t,
                   timeOk ? finished : nullptr) == 0) {
    LOGF("tru %02u: JSON qua dai, bo qua", a);
    return false;
  }

  if (!txq::main.enqueue(json)) {
    // SD lỗi: KHÔNG cập nhật seq/fp; đặt lại UNKNOWN để vòng sau so fp và thử chốt lại.
    LOGF("tru %02u: LOI ghi SD, se thu lai", a);
    s.last = PUMP_ST_UNKNOWN;
    return false;
  }
  s.rec.seq = seq;
  s.rec.fp = t.fp;
  s.hasRecord = true;
  reconAddSale(s.rec.win, t);   // cùng một lần ghi SD với seq -> Σ cửa sổ không lệch khi mất điện
  // Nếu mất điện trước khi lưu xong: lần boot sau đọc seq cũ -> chốt lại đúng txid này -> backend bỏ trùng.
  if (!txq::savePumpRecord(a, s.rec)) LOGF("tru %02u: canh bao - khong luu duoc seq", a);
  // Ghi SD XONG mới ack "2" — xem ackIfNotPendingCommit() ở trên (§14 mục 11.5a).
  if (t.status[1] == TXN_STATUS_DONE) s.ackDigit = ackDigitFor(t);
  char txid[40];
  formatTxId(txid, sizeof txid, g_config.stationCode, a, seq);
  LOGF("SALE %s tien=%lu gia=%lu", txid, (unsigned long)t.amount, (unsigned long)price);
  return true;
}

// Giao dịch BÙ (lớp 2-3): gapMl mL thiếu. Giá suy từ last18 (ảnh chụp "đang bơm" cuối — đi kèm làm metadata,
// KHÔNG tạo giao dịch riêng) khi có; nếu phiên này CHƯA từng thấy trụ đang bơm (vd phát hiện ngay lúc khởi động,
// trước khi có last18 nào) thì dùng giá đọc được lúc boot (`bootPrice`, không có metadata — CLAUDE.md §14 mục
// 12). Ghi SD y hệt commit() thường (SD trước, seq sau); ack '2' sau khi ghi xong. `reason`: "immediate" (phát
// hiện ngay sau x2, kể cả do ';') hoặc "boot" (phát hiện lúc khởi động, cửa sổ còn mở từ trước khi tắt).
void commitGapFill(uint8_t a, uint32_t gapMl, const char* reason) {
  PumpSlot& s = slots[a];
  uint32_t price = s.has18 ? derivePrice(s.last18) : s.bootPrice;
  PumpTxn gap;
  if (!buildGapTxn(gapMl, price, gap)) return;   // không last18 lẫn không giá boot -> không đủ dữ liệu, bỏ qua
  uint32_t seq = seqFor(s);
  char finished[32];
  bool timeOk = readIso(finished, sizeof finished);
  const PumpTxn* meta = s.has18 ? &s.last18 : nullptr;
  if (buildGapTxnJson(json, sizeof json, g_config.stationCode, a, seq, g_config.fuel[a], price, gap, reason, meta,
                      timeOk ? finished : nullptr) == 0) {
    LOGF("tru %02u: JSON giao dich bu qua dai, bo qua", a);
    return;
  }
  if (!txq::main.enqueue(json)) {
    LOGF("tru %02u: LOI ghi SD giao dich bu, se thu lai lan doi soat sau", a);
    return;
  }
  s.rec.seq = seq;
  s.hasRecord = true;
  reconAddSale(s.rec.win, gap);   // bù xong -> lần đóng cửa sổ theo lịch không báo lại đúng khoảng này nữa
  s.ackDigit = ackDigitFor(gap);  // = TXN_STATUS_DONE: ghi SD xong mới ack, giống commit() thường
  if (!txq::savePumpRecord(a, s.rec)) LOGF("tru %02u: canh bao - khong luu duoc seq (giao dich bu)", a);
  gapFillCount++;
  char txid[40];
  formatTxId(txid, sizeof txid, g_config.stationCode, a, seq);
  if (meta) LOGF("BU(%s) %s tien=%lu lit_mL=%lu gia=%lu (meta dang-bom: tien=%lu lit_raw=%lu)", reason, txid,
                 (unsigned long)gap.amount, (unsigned long)gapMl, (unsigned long)price,
                 (unsigned long)s.last18.amount, (unsigned long)s.last18.volumeRaw);
  else LOGF("BU(%s) %s tien=%lu lit_mL=%lu gia=%lu (khong co anh chup dang-bom, dung gia luc khoi dong)", reason,
            txid, (unsigned long)gap.amount, (unsigned long)gapMl, (unsigned long)price);
}

enum class Due : uint8_t { No, Normal, Forced };

// Thường: chỉ đọc đồng hồ tổng khi trụ RẢNH và giao dịch đang hiển thị đã chốt xong (last = DONE; chốt lỗi SD ->
// UNKNOWN) -> mọi lít đã chạy qua đồng hồ đều đã nằm trong Σ của cửa sổ.
// Trụ bận liên tục: quá hạn RECON_MAX_EXTENSION_MS mà chưa rảnh -> đóng CƯỠNG BỨC ngay sau một lần đọc giao dịch
// thành công đang bơm (nhịp an toàn: biết lượng đang bơm). Lượng đó bị trừ khỏi mốc và tính cho cửa sổ sau.
Due reconDue(uint8_t a) {
#if PUMP_HAS_TOTALIZER
  const PumpSlot& s = slots[a];
  uint32_t elapsed = millis() - s.reconAt;
  uint32_t interval = s.rec.win.open ? RECON_INTERVAL_MS : RECON_RETRY_MS;
  if (s.last == PUMP_ST_DONE) return elapsed >= interval ? Due::Normal : Due::No;
  if (s.last == PUMP_ST_ACTIVE && elapsed >= interval + RECON_MAX_EXTENSION_MS) return Due::Forced;
  return Due::No;
#else
  (void)a;
  return Due::No;
#endif
}

uint32_t nowSec() {
  ClockTime ct;
  return rtc::read(ct) ? rtc::secondsSince2000(ct) : 0;
}

void saveRecord(uint8_t a) {
  if (!txq::savePumpRecord(a, slots[a].rec)) LOGF("tru %02u: canh bao - khong luu duoc ban ghi seq/doi soat", a);
}

void closeWindow(uint8_t a, uint32_t total, bool hasCount, uint32_t count, bool forced) {
  PumpSlot& s = slots[a];
  ReconWindow& w = s.rec.win;
  uint32_t now = nowSec();
  uint32_t end = forced ? forcedCloseTotal(total, inProgressMl, w.open, w.startTotal) : total;
  if (!w.open) {
    // Lần đầu đời (hoặc thẻ mới): chỉ lấy mốc, KHÔNG báo lệch. windowIndex khởi tạo như seq (giây từ 2000 theo RTC).
    uint32_t idx = nextSeq(w.index != 0, w.index, now != 0, now);
    reconOpen(w, idx, end, count, now, forced);
    saveRecord(a);
    LOGF("tru %02u: doi soat - lay moc tong=%lu (cua so %lu)", a, (unsigned long)end, (unsigned long)idx);
    return;
  }
  ReconResult r = reconcile(w, end, hasCount, count, forced);
  switch (r.status) {
    case ReconStatus::Ok: break;
    case ReconStatus::Reset: {
      // Tụt < 1 L: đồng hồ chỉ lưu theo lít chẵn khi mất điện, BÌNH THƯỜNG — log nhẹ, không phải biến cố.
      // Tụt >= 1 L: RESET thật (mất điện lâu hơn, hoặc nguyên nhân khác, CLAUDE.md §14 mục 7) — ghi sự kiện rõ.
      // Cả 2 đều KHÔNG tạo giao dịch bù: không đủ cơ sở suy ra đã bơm bao nhiêu trước khi tụt.
      uint32_t drop = w.startTotal > end ? w.startTotal - end : 0;
      if (drop < RECON_MINOR_DROP_ML) {
        LOGF("tru %02u: dong ho tong tut nhe %lu mL (binh thuong sau mat dien, lam tron ve lit chan)", a,
             (unsigned long)drop);
      } else {
        LOGF("!!! tru %02u: dong ho tong TUT MANH %lu -> %lu (RESET, %lu mL)", a, (unsigned long)w.startTotal,
             (unsigned long)end, (unsigned long)drop);
      }
      break;
    }
    default:
      LOGF("!!! tru %02u: %s - dong ho %lu mL, da ghi %lu mL (%u gd), lech %ld mL%s", a, reconStatusName(r.status),
           (unsigned long)r.meterMl, (unsigned long)w.recordedMl, w.sales, (long)r.diffMl,
           w.afterReboot ? " (qua luc MASTER tat)" : "");
  }
  if (reconShouldReport(w, r)) {
    // Ghi biên bản ra SD TRƯỚC, gửi server sau. Lỗi ghi -> giữ cửa sổ, lần sau báo lại (cộng dồn): không im lặng.
    if (buildReconJson(json, sizeof json, g_config.stationCode, a, w, r, now) == 0 || !txq::recon.enqueue(json)) {
      LOGF("tru %02u: khong ghi duoc bien ban doi soat - giu cua so, lan sau bao lai", a);
      return;
    }
  }
  if (r.status == ReconStatus::Ok) reconOk++;
  else reconBad++;
  // DOWNTIME_GAP = thiếu thật vắt qua lúc MASTER tắt (CLAUDE.md §14 mục 12 "lúc boot"): biên bản ở trên đã ghi
  // lại số liệu để đối chiếu, giờ BÙ LUÔN bằng giao dịch (không chỉ báo cáo suông) — xem commitGapFill().
  // Gọi SAU khi mốc mới đã chốt (end/reconOpen bên dưới) nên không cần reconAddSale vào w (cửa sổ cũ sắp bỏ).
  if (r.status == ReconStatus::DowntimeGap && r.diffMl > 0) {
    // Sai số làm tròn (màn hình 0,01 L vs đồng hồ tổng theo mL) -> không đủ để bù, không Telegram. Không ảnh
    // hưởng biên bản đối soát đã gửi ở trên: chỉ chặn GIAO DỊCH bù, không chặn log/báo cáo.
    if (withinRoundingBudget(w, r.diffMl)) {
      LOGF("tru %02u: lech %ld mL qua luc MASTER tat trong nguong lam tron (%u gd) - bo qua, khong bu", a,
           (long)r.diffMl, w.sales);
    } else {
      commitGapFill(a, (uint32_t)r.diffMl, "boot");
    }
  }
  reconOpen(w, w.index + 1, end, count, now, forced);
  saveRecord(a);   // mốc mới + windowIndex mới bền qua reboot
}

// Sau khi xử lý xong lần đọc giao dịch: đọc đồng hồ tổng ĐỊNH KỲ nếu tới hạn (15 phút), không thì sang trụ kế.
// Đây là lịch ĐÓNG CỬA SỔ thường kỳ — tách biệt với GapCheck (đọc đồng hồ tổng NGAY sau mỗi x2, không đợi lịch
// này) nên không đụng slots[addr].reconAt ở đây khi đã có GapCheck lo trước đó trong cùng lượt.
void afterTxn() {
  Due d = reconDue(addr);
  if (d != Due::No) {
    slots[addr].reconAt = millis();
    pendingForced = d == Due::Forced;
    stableStart(confirm);
    bus.request(addr, CMD_READ_TOTAL);
    phase = Phase::WaitTotal;
    return;
  }
  next();
}

// Đọc đồng hồ tổng NGAY sau MỌI lần chốt x2 (bình thường hoặc bù) — CLAUDE.md §14 mục 11.2: không đợi cửa sổ
// 15 phút để phát hiện double-miss (bơm lỡ ngay trong lúc đang xử lý lần vừa chốt). KHÔNG đóng/mở lại cửa sổ
// (đó là việc của closeWindow() theo lịch riêng) — chỉ bù khi THIẾU THẬT (Missing/DowntimeGap, diffMl > 0) và
// có last18 để suy giá; Reset (tụt đồng hồ) chỉ ghi log, không bù (không đủ cơ sở suy lượng đã bơm).
void gapCheckNow(uint8_t a, uint32_t total) {
  PumpSlot& s = slots[a];
  ReconWindow& w = s.rec.win;
  if (!w.open) return;
  ReconResult r = reconcile(w, total, false, 0, false);
  if (r.status == ReconStatus::Reset) {
    uint32_t drop = w.startTotal > total ? w.startTotal - total : 0;
    if (drop >= RECON_MINOR_DROP_ML) LOGF("!!! tru %02u: dong ho tong TUT MANH %lu mL ngay sau x2 (RESET)", a,
                                          (unsigned long)drop);
    return;
  }
  if ((r.status == ReconStatus::Missing || r.status == ReconStatus::DowntimeGap) && r.diffMl > 0) {
    if (withinRoundingBudget(w, r.diffMl)) {
      LOGF("tru %02u: lech %ld mL ngay sau x2 trong nguong lam tron (%u gd) - bo qua, khong bu", a,
           (long)r.diffMl, w.sales);
      return;
    }
    LOGF("tru %02u: phat hien thieu %ld mL ngay sau x2 - bu luon, khong doi 15 phut", a, (long)r.diffMl);
    commitGapFill(a, (uint32_t)r.diffMl, "immediate");
  }
}
}  // namespace

namespace poller {

void begin() {
  bus.begin();
  for (uint8_t a = 1; a <= g_config.pumpCount; a++) {
    slots[a] = PumpSlot{};
    slots[a].last = PUMP_ST_UNKNOWN;
    slots[a].ackDigit = QUERY_ACK_DEFAULT;
    slots[a].hasRecord = txq::loadPumpRecord(a, slots[a].rec);
    ReconWindow& w = slots[a].rec.win;
    // Cửa sổ còn mở từ trước khi tắt -> đóng ngay lần rảnh đầu: lít chạy qua đồng hồ lúc MASTER tắt
    // (mất điện, reset) mà không có giao dịch tương ứng sẽ ra biên bản DOWNTIME_GAP.
    w.afterReboot = w.open;
    slots[a].reconAt = millis() - (w.open ? RECON_INTERVAL_MS : RECON_RETRY_MS);
    if (w.open) LOGF("tru %02u: khoi phuc cua so doi soat %lu (%lu mL, %u gd)", a, (unsigned long)w.index,
                     (unsigned long)w.recordedMl, w.sales);
  }
  addr = 0;
  // Khởi động: đọc giá + đồng hồ tổng của TỪNG trụ trước khi vào vòng quét thường — giống trình tự quan sát
  // được ở master gốc (§14 mục 9), và lấy mốc đối soát sớm hơn thay vì đợi cơ hội đầu tiên trong vòng quét.
  if (g_config.pumpCount > 0) {
    bootAddr = 1;
    bus.request(bootAddr, CMD_READ_PRICE);
    phase = Phase::BootPrice;
  } else {
    phase = Phase::Idle;
  }
}

void tick() {
  switch (phase) {
    case Phase::BootPrice: {
      BusResult r = bus.poll();
      if (r == BusResult::Busy) return;
      lastFrameEnd = millis();
      uint32_t price;
      if (r == BusResult::Ok && parsePrice(bus.payload(), bus.payloadLen(), price)) {
        slots[bootAddr].bootPrice = price;   // dự phòng cho giao dịch bù phát hiện lúc boot, trước khi có last18
        LOGF("tru %02u: khoi dong - gia %lu", bootAddr, (unsigned long)price);
      }
      bus.request(bootAddr, CMD_READ_TOTAL);
      phase = Phase::BootTotal;
      return;
    }

    case Phase::BootTotal: {
      BusResult r = bus.poll();
      if (r == BusResult::Busy) return;
      lastFrameEnd = millis();
      uint32_t total;
      // CHỈ đọc + log để biết trụ còn sống/đồng hồ ở đâu lúc khởi động (§14 mục 11.5b) — KHÔNG lấy làm mốc cửa
      // sổ ngay: trụ có thể đang hiển thị 1 giao dịch TỪ TRƯỚC lúc lắp MASTER (chưa kịp chốt qua vòng quét nào),
      // lấy mốc ngay bây giờ sẽ "nuốt" luôn lít của giao dịch đó vào mốc rồi lại cộng thêm lần nữa khi giao dịch
      // được chốt bình thường -> lệch EXCESS giả ngay lần đóng cửa sổ đầu tiên. Mốc THẬT vẫn lấy ở cơ hội đầu
      // tiên trụ rảnh trong vòng quét thường (closeWindow() nhánh "lần đầu đời"), như cũ.
      if (r == BusResult::Ok && parseTotalizer(bus.payload(), bus.payloadLen(), total))
        LOGF("tru %02u: khoi dong - tong %lu mL", bootAddr, (unsigned long)total);
      bootAddr++;
      if (bootAddr > g_config.pumpCount) {
        addr = 0;
        roundStart = millis();
        phase = Phase::Idle;
      } else {
        bus.request(bootAddr, CMD_READ_PRICE);
        phase = Phase::BootPrice;
      }
      return;
    }

    case Phase::Idle: {
      if (addr == 0) {
        if (millis() - roundStart < POLL_ROUND_MS) return;
        roundStart = millis();
        addr = 1;
      }
      // Địa chỉ offline (đủ số lần không trả lời): chỉ hỏi lại mỗi OFFLINE_RETRY_MS, không hỏi mỗi vòng (§11.5c).
      while (addr <= g_config.pumpCount) {
        PumpSlot& s = slots[addr];
        bool skip = s.fails >= PUMP_OFFLINE_FAILS && millis() - s.lastPollAt < OFFLINE_RETRY_MS;
        if (!skip) break;
        addr++;
      }
      if (addr > g_config.pumpCount) { addr = 0; return; }   // cả vòng còn lại vừa hỏi gần đây -> chờ vòng sau
      if (millis() - lastFrameEnd < PUMP_GAP_MS) return;
      slots[addr].lastPollAt = millis();
      bus.request(addr, CMD_READ_TXN, slots[addr].ackDigit);
      phase = Phase::WaitTxn;
      return;
    }

    case Phase::WaitTxn: {
      BusResult r = bus.poll();
      if (r == BusResult::Busy) return;
      lastFrameEnd = millis();
      PumpTxn t{};
      bool ok = r == BusResult::Ok && parseTxn(bus.payload(), bus.payloadLen(), t);
      markResult(addr, ok);
      uint8_t before = slots[addr].last;
      if (ok) {
        inProgressMl = t.done ? 0 : volumeToMl(t.volumeRaw, t.decimals);
        ackIfNotPendingCommit(addr, t);
        if (!t.done) { slots[addr].last18 = t; slots[addr].has18 = true; }
      }
      if (ok && shouldCommit(addr, t)) {
        pending = t;
        prevLast = before;
        stableStart(confirm);
        if (stableFeed(confirm, txnKey(t), READ_CONFIRM_COUNT, READ_CONFIRM_MAX_TRIES) == Stable::Confirmed) {
          bus.request(addr, CMD_READ_PRICE);
          phase = Phase::WaitPrice;
        } else {
          bus.request(addr, CMD_READ_TXN, slots[addr].ackDigit);   // đọc lại NGAY: chỉ chốt khi số đã đứng
          phase = Phase::ConfirmTxn;
        }
        return;
      }
      if (ok) { afterTxn(); return; }
      // Khung hỏng nhưng ĐỌC ĐƯỢC: nếu đang ACTIVE và trạng thái cho thấy vừa "xong" (';' ở tiền/lít, §14 mục
      // 5c/5e) -> giao dịch vừa hiển thị đã bị xoá TRƯỚC KHI đọc được số nào. Không có số để chốt bình thường;
      // đọc đồng hồ tổng NGAY để bù bằng last18 làm metadata (§14 mục 11.2).
      char st[3];
      if (r == BusResult::Ok && before == PUMP_ST_ACTIVE && slots[addr].has18 &&
          peekStatus(bus.payload(), bus.payloadLen(), st) && st[1] == TXN_STATUS_DONE) {
        slots[addr].last = PUMP_ST_DONE;
        LOGF("tru %02u: CANH BAO - giao dich bi xoa (;) truoc khi doc duoc so nao - doi soat ngay", addr);
        bus.request(addr, CMD_READ_TOTAL);
        phase = Phase::GapCheck;
        return;
      }
      next();
      return;
    }

    case Phase::ConfirmTxn: {
      BusResult r = bus.poll();
      if (r == BusResult::Busy) return;
      lastFrameEnd = millis();
      PumpTxn t{};
      bool ok = r == BusResult::Ok && parseTxn(bus.payload(), bus.payloadLen(), t);
      if (ok) ackIfNotPendingCommit(addr, t);
      char st[3];
      bool wiped = !ok && r == BusResult::Ok && peekStatus(bus.payload(), bus.payloadLen(), st) &&
                   st[1] == TXN_STATUS_DONE;
      if (wiped) {
        // Giao dịch bị xoá (';') TRONG LÚC đang xác nhận: không còn gì để đọc lại. Đã có pending từ lần đọc
        // trước (status done, chỉ chưa xác nhận kép) thì chốt luôn số đó — còn hơn mất cả giao dịch, cùng
        // nguyên tắc với nhánh "trụ bơm lần mới ngay" bên dưới. Chưa có pending nào (lần đọc ĐẦU đã '2' lẫn
        // ';' luôn) thì không có số để chốt -> đi thẳng đối soát bù bằng last18.
        slots[addr].last = PUMP_ST_DONE;
        if (pending.amount > 0) {
          LOGF("tru %02u: giao dich bi xoa khi dang xac nhan - chot so da thay (chua xac nhan kep)", addr);
          bus.request(addr, CMD_READ_PRICE);
          phase = Phase::WaitPrice;
        } else {
          LOGF("tru %02u: giao dich bi xoa truoc khi co so nao de chot - doi soat ngay", addr);
          bus.request(addr, CMD_READ_TOTAL);
          phase = Phase::GapCheck;
        }
        return;
      }
      Stable st2;
      if (!ok) {
        confirm.same = 0;     // khung hỏng/timeout cắt chuỗi khớp
        st2 = ++confirm.tries >= READ_CONFIRM_MAX_TRIES ? Stable::GaveUp : Stable::More;
      } else if (!t.done) {
        // Trụ đã bơm lần MỚI trước khi kịp xác nhận: chốt số đã thấy (dù chưa xác nhận) còn hơn mất cả giao dịch.
        unsettledCommits++;
        LOGF("tru %02u: CANH BAO - chot khong kip xac nhan (tru bom lan moi ngay)", addr);
        inProgressMl = volumeToMl(t.volumeRaw, t.decimals);
        slots[addr].last = PUMP_ST_ACTIVE;
        bus.request(addr, CMD_READ_PRICE);
        phase = Phase::WaitPrice;
        return;
      } else {
        st2 = stableFeed(confirm, txnKey(t), READ_CONFIRM_COUNT, READ_CONFIRM_MAX_TRIES);
        pending = t;          // luôn giữ lần đọc MỚI nhất
      }
      if (st2 == Stable::Confirmed) {
        if (pending.amount == 0) { next(); return; }   // số đứng ở 0 -> không có gì để chốt
        bus.request(addr, CMD_READ_PRICE);
        phase = Phase::WaitPrice;
      } else if (st2 == Stable::More) {
        bus.request(addr, CMD_READ_TXN, slots[addr].ackDigit);
      } else {
        // Số vẫn nhảy / trụ không trả lời: KHÔNG chốt, trả trạng thái cũ -> vòng quét sau thử lại từ đầu.
        LOGF("tru %02u: so chua dung sau %u lan doc - de vong sau", addr, confirm.tries);
        slots[addr].last = prevLast;
        next();
      }
      return;
    }

    case Phase::WaitPrice: {
      BusResult r = bus.poll();
      if (r == BusResult::Busy) return;
      lastFrameEnd = millis();
      uint32_t price = 0;
      if (!(r == BusResult::Ok && parsePrice(bus.payload(), bus.payloadLen(), price))) price = 0;  // -> tính từ tiền/lit
      if (!commit(addr, pending, price)) { next(); return; }   // chốt lỗi -> tự thử lại vòng sau, KHÔNG GapCheck
      // Đọc đồng hồ tổng NGAY sau MỌI x2 chốt được (§14 mục 11.2) — không đợi lịch đóng cửa sổ 15 phút của afterTxn().
      bus.request(addr, CMD_READ_TOTAL);
      phase = Phase::GapCheck;
      return;
    }

    case Phase::GapCheck: {
      BusResult r = bus.poll();
      if (r == BusResult::Busy) return;
      lastFrameEnd = millis();
      uint32_t total;
      if (r == BusResult::Ok && parseTotalizer(bus.payload(), bus.payloadLen(), total)) gapCheckNow(addr, total);
      afterTxn();   // lịch đóng cửa sổ ĐỊNH KỲ (15 phút) vẫn chạy độc lập, không bị thay thế bởi GapCheck
      return;
    }

    case Phase::WaitTotal: {   // lỗi đọc đồng hồ tổng KHÔNG tính là trụ offline (lệnh 7 — vẫn có mục [Unknown], §14)
      BusResult r = bus.poll();
      if (r == BusResult::Busy) return;
      lastFrameEnd = millis();
      uint32_t total;
      if (r == BusResult::Ok && parseTotalizer(bus.payload(), bus.payloadLen(), total)) {
        // Đóng thường: trụ rảnh -> đồng hồ phải ĐỨNG; đọc lại tới khi READ_CONFIRM_COUNT lần khớp.
        // Đóng cưỡng bức: trụ đang bơm, đồng hồ chạy -> không thể khớp; đã bù bằng lượng đang bơm + dung sai nới.
        if (!pendingForced) {
          Stable st = stableFeed(confirm, total, READ_CONFIRM_COUNT, READ_CONFIRM_MAX_TRIES);
          if (st == Stable::More) { bus.request(addr, CMD_READ_TOTAL); return; }
          if (st == Stable::GaveUp) {
            LOGF("tru %02u: dong ho tong chua dung - doi soat de lan sau", addr);
            // reconAt đã = lúc bắt đầu đọc -> cửa sổ chưa mở thì tự thử lại sau RECON_RETRY_MS; đang mở thì kéo lịch lại gần.
            if (slots[addr].rec.win.open) slots[addr].reconAt = millis() - RECON_INTERVAL_MS + RECON_RETRY_MS;
            next();
            return;
          }
        }
#if PUMP_HAS_COUNTER
        pendingTotal = total;
        bus.request(addr, CMD_READ_COUNT);
        phase = Phase::WaitCount;
        return;
#else
        closeWindow(addr, total, false, 0, pendingForced);
#endif
      }
      next();
      return;
    }

    case Phase::WaitCount: {
      BusResult r = bus.poll();
      if (r == BusResult::Busy) return;
      lastFrameEnd = millis();
      uint32_t count;
      if (r == BusResult::Ok && parseCounter(bus.payload(), bus.payloadLen(), count)) closeWindow(addr, pendingTotal, true, count, pendingForced);
      next();
      return;
    }
  }
}

void printStatus() {
  for (uint8_t a = 1; a <= g_config.pumpCount; a++) {
    const PumpSlot& s = slots[a];
    LOGF("tru %02u %-12s %s seq=%lu doisoat=%s %lumL/%ugd", a, g_config.fuel[a],
         s.fails >= PUMP_OFFLINE_FAILS ? "OFFLINE" : (s.last == PUMP_ST_DONE ? "xong" : s.last == PUMP_ST_ACTIVE ? "dang bom" : "?"),
         (unsigned long)s.rec.seq, s.rec.win.open ? "mo" : "chua", (unsigned long)s.rec.win.recordedMl, s.rec.win.sales);
  }
}

}  // namespace poller

namespace poller {
uint8_t onlineCount() {
  uint8_t n = 0;
  for (uint8_t a = 1; a <= g_config.pumpCount; a++) {
    if (slots[a].last != PUMP_ST_UNKNOWN && slots[a].fails < PUMP_OFFLINE_FAILS) n++;
  }
  return n;
}
}  // namespace poller

namespace poller {
uint32_t reconOkCount() { return reconOk; }
uint32_t reconMismatchCount() { return reconBad; }
uint32_t unsettledCommitCount() { return unsettledCommits; }
uint32_t gapFillTxnCount() { return gapFillCount; }
}  // namespace poller
