#include "poller.h"
#include "config.h"
#include "rs485_pump.h"
#include "rtc_clock.h"
#include "txqueue.h"
#include "log.h"

namespace {
enum class Phase : uint8_t { Idle, WaitTxn, ConfirmTxn, WaitPrice, WaitTotal, WaitCount };

struct PumpSlot {
  uint8_t last;        // trạng thái lần đọc trước (ST_*)
  uint8_t fails;
  bool hasRecord;      // đã có seq/fp (từ SD hoặc đã chốt từ lúc boot)
  PumpRecord rec;      // seq/fp + cửa sổ đối soát. RAM là nguồn chuẩn sau khi boot; SD để sống qua reboot
  uint32_t reconAt;    // millis lần đọc đồng hồ tổng gần nhất
};

PumpSlot slots[MAX_PUMPS + 1];
PumpBus bus;
Phase phase = Phase::Idle;
uint8_t addr = 0;           // 0 = giữa hai vòng
uint32_t roundStart = 0;
uint32_t lastFrameEnd = 0;
PumpTxn pending;
uint32_t pendingTotal = 0;
bool pendingForced = false;
uint32_t inProgressMl = 0;  // lít đang bơm (chưa chốt) của trụ vừa đọc — dùng khi đóng cưỡng bức
uint32_t reconOk = 0, reconBad = 0;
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

uint32_t seqFor(PumpSlot& s) {
  ClockTime ct;
  bool rtcOk = !s.hasRecord && rtc::read(ct);
  if (!s.hasRecord && !rtcOk) LOGF("CANH BAO: RTC khong hop le, seq bat dau tu 1 (co the trung txid cu)");
  return nextSeq(s.hasRecord, s.rec.seq, rtcOk, rtcOk ? rtc::secondsSince2000(ct) : 0);
}

void commit(uint8_t a, const PumpTxn& t, uint32_t price) {
  PumpSlot& s = slots[a];
  uint32_t seq = seqFor(s);
  if (price == 0) price = derivePrice(t);

  char finished[32];
  ClockTime ct;
  bool timeOk = rtc::read(ct);
  if (timeOk) rtc::formatIso(ct, finished, sizeof finished);   // không có giờ -> null, backend dùng receivedAt
  if (buildTxnJson(json, sizeof json, g_config.stationCode, a, seq, g_config.fuel[a], price, t,
                   timeOk ? finished : nullptr) == 0) {
    LOGF("tru %02u: JSON qua dai, bo qua", a);
    return;
  }

  if (!txq::main.enqueue(json)) {
    // SD lỗi: KHÔNG cập nhật seq/fp; đặt lại UNKNOWN để vòng sau so fp và thử chốt lại.
    LOGF("tru %02u: LOI ghi SD, se thu lai", a);
    s.last = PUMP_ST_UNKNOWN;
    return;
  }
  s.rec.seq = seq;
  s.rec.fp = t.fp;
  s.hasRecord = true;
  reconAddSale(s.rec.win, t);   // cùng một lần ghi SD với seq -> Σ cửa sổ không lệch khi mất điện
  // Nếu mất điện trước khi lưu xong: lần boot sau đọc seq cũ -> chốt lại đúng txid này -> backend bỏ trùng.
  if (!txq::savePumpRecord(a, s.rec)) LOGF("tru %02u: canh bao - khong luu duoc seq", a);
  char txid[40];
  formatTxId(txid, sizeof txid, g_config.stationCode, a, seq);
  LOGF("SALE %s tien=%lu gia=%lu", txid, (unsigned long)t.amount, (unsigned long)price);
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
    case ReconStatus::Reset:
      LOGF("!!! tru %02u: dong ho tong TUT %lu -> %lu (RESET)", a, (unsigned long)w.startTotal, (unsigned long)end);
      break;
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
  reconOpen(w, w.index + 1, end, count, now, forced);
  saveRecord(a);   // mốc mới + windowIndex mới bền qua reboot
}

// Sau khi xử lý xong lần đọc giao dịch: đọc đồng hồ tổng nếu tới hạn, không thì sang trụ kế.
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
}  // namespace

namespace poller {

void begin() {
  bus.begin();
  for (uint8_t a = 1; a <= g_config.pumpCount; a++) {
    slots[a] = PumpSlot{};
    slots[a].last = PUMP_ST_UNKNOWN;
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
  phase = Phase::Idle;
}

void tick() {
  switch (phase) {
    case Phase::Idle:
      if (addr == 0) {
        if (millis() - roundStart < POLL_ROUND_MS) return;
        roundStart = millis();
        addr = 1;
      }
      if (millis() - lastFrameEnd < PUMP_GAP_MS) return;
      bus.request(addr, CMD_READ_TXN);
      phase = Phase::WaitTxn;
      return;

    case Phase::WaitTxn: {
      BusResult r = bus.poll();
      if (r == BusResult::Busy) return;
      lastFrameEnd = millis();
      PumpTxn t{};
      bool ok = r == BusResult::Ok && parseTxn(bus.payload(), bus.payloadLen(), t);
      markResult(addr, ok);
      if (ok) inProgressMl = t.done ? 0 : volumeToMl(t.volumeRaw, t.decimals);
      uint8_t before = slots[addr].last;
      if (ok && shouldCommit(addr, t)) {
        pending = t;
        prevLast = before;
        stableStart(confirm);
        if (stableFeed(confirm, txnKey(t), READ_CONFIRM_COUNT, READ_CONFIRM_MAX_TRIES) == Stable::Confirmed) {
          bus.request(addr, CMD_READ_PRICE);
          phase = Phase::WaitPrice;
        } else {
          bus.request(addr, CMD_READ_TXN);   // đọc lại NGAY: chỉ chốt khi số đã đứng
          phase = Phase::ConfirmTxn;
        }
        return;
      }
      if (ok) afterTxn(); else next();
      return;
    }

    case Phase::ConfirmTxn: {
      BusResult r = bus.poll();
      if (r == BusResult::Busy) return;
      lastFrameEnd = millis();
      PumpTxn t{};
      bool ok = r == BusResult::Ok && parseTxn(bus.payload(), bus.payloadLen(), t);
      Stable st;
      if (!ok) {
        confirm.same = 0;     // khung hỏng/timeout cắt chuỗi khớp
        st = ++confirm.tries >= READ_CONFIRM_MAX_TRIES ? Stable::GaveUp : Stable::More;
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
        st = stableFeed(confirm, txnKey(t), READ_CONFIRM_COUNT, READ_CONFIRM_MAX_TRIES);
        pending = t;          // luôn giữ lần đọc MỚI nhất
      }
      if (st == Stable::Confirmed) {
        if (pending.amount == 0) { next(); return; }   // số đứng ở 0 -> không có gì để chốt
        bus.request(addr, CMD_READ_PRICE);
        phase = Phase::WaitPrice;
      } else if (st == Stable::More) {
        bus.request(addr, CMD_READ_TXN);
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
      commit(addr, pending, price);
      afterTxn();
      return;
    }

    case Phase::WaitTotal: {   // lỗi đọc đồng hồ tổng KHÔNG tính là trụ offline (lệnh 6 còn là giả thuyết)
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
}  // namespace poller
