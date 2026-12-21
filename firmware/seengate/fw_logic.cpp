#include "fw_logic.h"

uint32_t fnv1a(const char* data, size_t len, uint32_t h) {
  for (size_t i = 0; i < len; i++) { h ^= (uint8_t)data[i]; h *= 16777619UL; }
  return h;
}

void sanitizeFuelName(char* s) {
  for (; *s; s++) {
    uint8_t c = (uint8_t)*s;
    if (c == '"' || c == '\\') *s = ' ';
    else if (c < 0x20 || c > 0x7E) *s = '?';
  }
}

void roundVolume(uint32_t raw, uint8_t decimals, uint32_t& outRaw, uint8_t& outDecimals) {
  while (decimals > 3) { raw = (raw + 5) / 10; decimals--; }
  outRaw = raw;
  outDecimals = decimals;
}

uint32_t derivePrice(const PumpTxn& t) {
  if (t.volumeRaw == 0) return 0;
  uint64_t scale = 1;
  for (uint8_t i = 0; i < t.decimals; i++) scale *= 10;
  uint64_t price = ((uint64_t)t.amount * scale + t.volumeRaw / 2) / t.volumeRaw;
  // Khung bất thường (vd 99.999.999 đ / 0,0001 L) cho giá > uint32: trước đây ép kiểu cắt bit -> gửi giá rác.
  return price > 0xFFFFFFFFULL ? 0 : (uint32_t)price;   // 0 = không xác định
}

bool evaluateReading(uint8_t& lastState, bool hasRecord, uint32_t lastFp, const PumpTxn& t) {
  bool commit = false;
  if (t.done && t.amount > 0) {
    if (lastState == PUMP_ST_ACTIVE) commit = true;
    else if (lastState == PUMP_ST_UNKNOWN) commit = !hasRecord || lastFp != t.fp;
  }
  lastState = t.done ? PUMP_ST_DONE : PUMP_ST_ACTIVE;
  return commit;
}

void stableStart(StableRead& s) { s.value = 0; s.same = 0; s.tries = 0; }

Stable stableFeed(StableRead& s, uint32_t value, uint8_t need, uint8_t maxTries) {
  if (s.tries < 255) s.tries++;
  if (s.same > 0 && s.value == value) {
    if (s.same < 255) s.same++;
  } else {
    s.value = value;
    s.same = 1;
  }
  if (s.same >= need) return Stable::Confirmed;
  return s.tries >= maxTries ? Stable::GaveUp : Stable::More;
}

uint32_t txnKey(const PumpTxn& t) {
  uint32_t h = t.fp;
  h = fnv1a(reinterpret_cast<const char*>(&t.amount), sizeof t.amount, h);
  h = fnv1a(reinterpret_cast<const char*>(&t.volumeRaw), sizeof t.volumeRaw, h);
  return h;
}

uint32_t nextSeq(bool hasRecord, uint32_t lastSeq, bool rtcOk, uint32_t rtcSecondsSince2000) {
  if (hasRecord) return lastSeq + 1;
  return rtcOk ? rtcSecondsSince2000 : 1;
}

int formatTxId(char* out, size_t len, const char* stationCode, uint8_t dispenser, uint32_t seq) {
  return snprintf_P(out, len, PSTR("%s-%02u-%lu"), stationCode, dispenser, (unsigned long)seq);
}

size_t buildTxnJson(char* out, size_t len, const char* stationCode, uint8_t dispenser, uint32_t seq,
                    const char* fuelName, uint32_t unitPrice, const PumpTxn& t, const char* finishedIso) {
  char txid[40], volume[16], finished[32];
  int k = formatTxId(txid, sizeof txid, stationCode, dispenser, seq);
  if (k <= 0 || k >= (int)sizeof txid) return 0;
  uint32_t vol;
  uint8_t dec;
  roundVolume(t.volumeRaw, t.decimals, vol, dec);
  formatScaled(vol, dec, volume, sizeof volume);
  if (finishedIso) {
    k = snprintf_P(finished, sizeof finished, PSTR("\"%s\""), finishedIso);
    if (k <= 0 || k >= (int)sizeof finished) return 0;
  } else {
    strcpy_P(finished, PSTR("null"));
  }
  int n = snprintf_P(out, len,
      PSTR("{\"stationId\":\"%s\",\"dispenser\":\"%02u\",\"pumpCode\":\"%lu\",\"deviceTxId\":\"%s\","
           "\"fuelType\":\"%s\",\"unitPrice\":%lu,\"volume\":%s,\"amount\":%lu,\"finishedAt\":%s}"),
      stationCode, dispenser, (unsigned long)seq, txid, fuelName, (unsigned long)unitPrice, volume,
      (unsigned long)t.amount, finished);
  return (n > 0 && n < (int)len) ? (size_t)n : 0;
}

bool buildGapTxn(uint32_t gapMl, uint32_t price, PumpTxn& gap) {
  if (gapMl == 0 || price == 0) return false;
  gap = PumpTxn{};
  gap.decimals = TXN_VOLUME_DECIMALS;
  gap.volumeRaw = (gapMl + 5) / 10;   // mL -> centilít (TXN_VOLUME_DECIMALS=2), làm tròn nửa lên
  uint64_t amount = ((uint64_t)gapMl * price + 500) / 1000;   // gapMl(mL) * giá(đ/L) / 1000, làm tròn nửa lên
  gap.amount = amount > 0xFFFFFFFFULL ? 0xFFFFFFFFUL : (uint32_t)amount;
  gap.status[0] = '0'; gap.status[1] = TXN_STATUS_DONE; gap.status[2] = 0;
  gap.done = true;
  gap.fp = fnv1a(reinterpret_cast<const char*>(&gapMl), sizeof gapMl);
  return true;
}

size_t buildGapTxnJson(char* out, size_t len, const char* stationCode, uint8_t dispenser, uint32_t seq,
                       const char* fuelName, uint32_t unitPrice, const PumpTxn& gap, const char* reason,
                       const PumpTxn* last18, const char* finishedIso) {
  char txid[40], volume[16], metaVolume[96], finished[32];
  int k = formatTxId(txid, sizeof txid, stationCode, dispenser, seq);
  if (k <= 0 || k >= (int)sizeof txid) return 0;
  uint32_t vol; uint8_t dec;
  roundVolume(gap.volumeRaw, gap.decimals, vol, dec);
  formatScaled(vol, dec, volume, sizeof volume);
  metaVolume[0] = 0;
  if (last18) {
    char v[16];
    roundVolume(last18->volumeRaw, last18->decimals, vol, dec);
    formatScaled(vol, dec, v, sizeof v);
    snprintf_P(metaVolume, sizeof metaVolume, PSTR(",\"gapMeta\":{\"lastActiveAmount\":%lu,\"lastActiveVolume\":%s}"),
               (unsigned long)last18->amount, v);
  }
  if (finishedIso) {
    k = snprintf_P(finished, sizeof finished, PSTR("\"%s\""), finishedIso);
    if (k <= 0 || k >= (int)sizeof finished) return 0;
  } else {
    strcpy_P(finished, PSTR("null"));
  }
  int n = snprintf_P(out, len,
      PSTR("{\"stationId\":\"%s\",\"dispenser\":\"%02u\",\"pumpCode\":\"%lu\",\"deviceTxId\":\"%s\","
           "\"fuelType\":\"%s\",\"unitPrice\":%lu,\"volume\":%s,\"amount\":%lu,\"finishedAt\":%s,"
           "\"gapFill\":true,\"gapReason\":\"%s\"%s}"),
      stationCode, dispenser, (unsigned long)seq, txid, fuelName, (unsigned long)unitPrice, volume,
      (unsigned long)gap.amount, finished, reason, metaVolume);
  return (n > 0 && n < (int)len) ? (size_t)n : 0;
}

size_t buildRequestHeader(char* out, size_t len, const char* path, const char* host, uint16_t port,
                          const char* stationCode, const char* apiKey, size_t contentLength) {
  int n = snprintf_P(out, len,
      PSTR("POST %s HTTP/1.1\r\nHost: %s:%u\r\nX-Station-Id: %s\r\nX-Api-Key: %s\r\n"
           "Content-Type: application/json\r\nContent-Length: %u\r\nConnection: close\r\n\r\n"),
      path, host, (unsigned)port, stationCode, apiKey, (unsigned)contentLength);
  return (n > 0 && n < (int)len) ? (size_t)n : 0;
}

uint32_t volumeToMl(uint32_t raw, uint8_t decimals) {
  uint64_t v = raw;
  for (; decimals < 3; decimals++) v *= 10;
  for (; decimals > 3; decimals--) v = (v + 5) / 10;
  return v > 0xFFFFFFFFULL ? 0xFFFFFFFFUL : (uint32_t)v;
}

static uint32_t pow10u(uint8_t n) {
  uint32_t p = 1;
  while (n--) p *= 10;
  return p;
}

uint32_t mlToTotalUnits(uint32_t ml) {
#if TOTAL_DECIMALS >= 3
  return (uint32_t)((uint64_t)ml * pow10u(TOTAL_DECIMALS - 3));
#else
  uint32_t div = pow10u(3 - TOTAL_DECIMALS);
  return (uint32_t)(((uint64_t)ml + div / 2) / div);
#endif
}

uint32_t totalMinus(uint32_t total, uint32_t units) {
  const uint32_t mod = pow10u(TOTAL_LEN);
  units %= mod;
  return total >= units ? total - units : mod - (units - total);
}

uint32_t forcedCloseTotal(uint32_t total, uint32_t inProgressMl, bool windowOpen, uint32_t startTotal) {
  uint32_t end = totalMinus(total, mlToTotalUnits(inProgressMl));
  if (windowOpen && end < startTotal && startTotal - end <= mlToTotalUnits(RECON_TOL_FORCED_ML)) return startTotal;
  return end;
}

void reconOpen(ReconWindow& w, uint32_t index, uint32_t total, uint32_t count, uint32_t nowSec, bool forced) {
  w.open = true;
  w.forcedOpen = forced;
  w.afterReboot = false;
  w.index = index;
  w.fromSec = nowSec;
  w.startTotal = total;
  w.startCount = count;
  w.recordedMl = 0;
  w.sales = 0;
}

void reconAddSale(ReconWindow& w, const PumpTxn& t) {
  if (!w.open) return;
  uint32_t ml = volumeToMl(t.volumeRaw, t.decimals);
  w.recordedMl = (0xFFFFFFFFUL - w.recordedMl < ml) ? 0xFFFFFFFFUL : w.recordedMl + ml;
  if (w.sales < 0xFFFF) w.sales++;
}

uint32_t reconTolerance(const ReconWindow& w, bool forcedClose) {
  uint32_t tol = RECON_TOL_BASE_ML + (uint32_t)w.sales * RECON_TOL_PER_SALE_ML;
  if (w.forcedOpen) tol += RECON_TOL_FORCED_ML;
  if (forcedClose) tol += RECON_TOL_FORCED_ML;
  return tol;
}

ReconResult reconcile(const ReconWindow& w, uint32_t endTotal, bool hasCount, uint32_t endCount, bool forcedClose) {
  ReconResult r{ReconStatus::Ok, endTotal, 0, 0, -1, forcedClose};
  const uint32_t mod = pow10u(TOTAL_LEN);
  uint32_t delta;
  if (endTotal >= w.startTotal) {
    delta = endTotal - w.startTotal;
  } else if (w.startTotal >= mod / 10 * 9 && endTotal < mod / 10) {
    delta = mod - w.startTotal + endTotal;   // quay vòng
  } else {
    r.status = ReconStatus::Reset;
    return r;
  }
  r.meterMl = volumeToMl(delta, TOTAL_DECIMALS);
  int64_t diff = (int64_t)r.meterMl - (int64_t)w.recordedMl;
  if (diff > 2147483647L) diff = 2147483647L;
  if (diff < (-2147483647L - 1)) diff = (-2147483647L - 1);
  r.diffMl = (int32_t)diff;
  int64_t tol = reconTolerance(w, forcedClose);
  bool missing = diff > tol;
  bool excess = diff < -tol;
  if (hasCount) {
    if (endCount < w.startCount) { r.status = ReconStatus::Reset; return r; }
    uint32_t cd = endCount - w.startCount;
    r.counterDelta = cd > (uint32_t)2147483647L ? 2147483647L : (int32_t)cd;
    if (cd > w.sales) missing = true;        // trụ đếm nhiều lần bơm hơn số đã chốt
    else if (cd < w.sales) excess = true;
  }
  if (missing) r.status = w.afterReboot ? ReconStatus::DowntimeGap : ReconStatus::Missing;   // thiếu ưu tiên hơn dư
  else if (excess) r.status = ReconStatus::Excess;
  return r;
}

bool reconShouldReport(const ReconWindow& w, const ReconResult& r) {
  return r.status != ReconStatus::Ok || w.index % RECON_SNAPSHOT_EVERY == 0;
}

bool withinRoundingBudget(const ReconWindow& w, int32_t diffMl) {
  uint32_t absDiff = diffMl < 0 ? (uint32_t)(-diffMl) : (uint32_t)diffMl;
  uint32_t budget = (uint32_t)RECON_ROUNDING_ML_PER_SALE * ((uint32_t)w.sales + 1);
  return absDiff <= budget;
}

const char* reconStatusName(ReconStatus s) {
  switch (s) {
    case ReconStatus::Ok:          return "OK";
    case ReconStatus::Missing:     return "MISSING";
    case ReconStatus::Excess:      return "EXCESS";
    case ReconStatus::DowntimeGap: return "DOWNTIME_GAP";
    case ReconStatus::Reset:       return "RESET";
  }
  return "UNKNOWN";
}

static void isoOrNull(uint32_t sec, char* out, size_t len) {
  if (sec == 0) { strcpy_P(out, PSTR("null")); return; }
  ClockTime t;
  rtc::fromSecondsSince2000(sec, t);
  out[0] = '"';
  rtc::formatIso(t, out + 1, len - 2);
  strcat(out, "\"");
}

size_t buildReconJson(char* out, size_t len, const char* stationCode, uint8_t dispenser, const ReconWindow& w,
                      const ReconResult& r, uint32_t nowSec) {
  char from[32], to[32], count[12];
  isoOrNull(w.fromSec, from, sizeof from);
  isoOrNull(nowSec, to, sizeof to);
  if (r.counterDelta < 0) strcpy_P(count, PSTR("null"));
  else snprintf_P(count, sizeof count, PSTR("%ld"), (long)r.counterDelta);
  int n = snprintf_P(out, len,
      PSTR("{\"stationId\":\"%s\",\"dispenser\":\"%02u\",\"reconId\":\"%s-%02u-W%lu\",\"windowIndex\":%lu,"
           "\"status\":\"%s\",\"totalStart\":%lu,\"totalEnd\":%lu,\"totalDecimals\":%u,\"meterMl\":%lu,"
           "\"recordedMl\":%lu,\"diffMl\":%ld,\"sales\":%u,\"counterDelta\":%s,\"afterReboot\":%s,\"forced\":%s,"
           "\"from\":%s,\"to\":%s}"),
      stationCode, dispenser, stationCode, dispenser, (unsigned long)w.index, (unsigned long)w.index,
      reconStatusName(r.status), (unsigned long)w.startTotal, (unsigned long)r.endTotal, (unsigned)TOTAL_DECIMALS,
      (unsigned long)r.meterMl, (unsigned long)w.recordedMl, (long)r.diffMl, (unsigned)w.sales, count,
      w.afterReboot ? "true" : "false", (r.forced || w.forcedOpen) ? "true" : "false",   // %s RAM: %S trên host là wchar
      from, to);
  return (n > 0 && n < (int)len) ? (size_t)n : 0;
}

static uint32_t recordCheck(const PumpRecord& r) {
  const ReconWindow& w = r.win;
  uint32_t flags = (w.open ? 1u : 0u) | (w.forcedOpen ? 2u : 0u);
  return r.seq ^ r.fp ^ r.gen ^ flags ^ w.index ^ w.fromSec ^ w.startTotal ^ w.startCount ^ w.recordedMl ^ w.sales
         ^ 0x5EE6A7E5UL;
}

size_t formatPumpRecord(char* out, size_t len, const PumpRecord& r) {
  const ReconWindow& w = r.win;
  unsigned flags = (w.open ? 1u : 0u) | (w.forcedOpen ? 2u : 0u);
  int n = snprintf_P(out, len, PSTR("%lu %lu %lu %u %lu %lu %lu %lu %lu %u %lu\n"),
                     (unsigned long)r.seq, (unsigned long)r.fp, (unsigned long)r.gen, flags,
                     (unsigned long)w.index, (unsigned long)w.fromSec, (unsigned long)w.startTotal,
                     (unsigned long)w.startCount, (unsigned long)w.recordedMl, (unsigned)w.sales,
                     (unsigned long)recordCheck(r));
  return (n > 0 && n < (int)len) ? (size_t)n : 0;
}

bool parsePumpRecord(const char* line, PumpRecord& r) {
  uint32_t v[11];
  uint8_t n = 0;
  const char* p = line;
  while (n < 11) {
    while (*p == ' ') p++;
    if (*p < '0' || *p > '9') break;
    char* end;
    v[n++] = strtoul(p, &end, 10);
    p = end;
  }
  while (*p == ' ' || *p == '\r' || *p == '\n') p++;
  if (*p != 0) return false;   // rác / quá nhiều trường
  PumpRecord x{};
  if (n == 3) {                // định dạng cũ
    if (v[2] != (v[0] ^ v[1] ^ 0xA5A5A5A5UL)) return false;
    x.seq = v[0]; x.fp = v[1];
    r = x;
    return true;
  }
  if (n != 11 || v[3] > 3 || v[9] > 0xFFFF) return false;
  x.seq = v[0]; x.fp = v[1]; x.gen = v[2];
  x.win.open = v[3] & 1; x.win.forcedOpen = (v[3] & 2) != 0;
  x.win.index = v[4]; x.win.fromSec = v[5]; x.win.startTotal = v[6]; x.win.startCount = v[7];
  x.win.recordedMl = v[8]; x.win.sales = (uint16_t)v[9];
  if (v[10] != recordCheck(x)) return false;
  r = x;
  return true;
}

bool pickPumpRecord(bool okA, const PumpRecord& a, bool okB, const PumpRecord& b, PumpRecord& out) {
  if (!okA && !okB) return false;
  if (okA && okB) {
    bool aNewer = a.gen != b.gen ? a.gen > b.gen : a.seq >= b.seq;   // gen bằng nhau: định dạng cũ -> theo seq
    out = aNewer ? a : b;
  } else {
    out = okA ? a : b;
  }
  return true;
}

int parseHttpStatus(const char* statusLine) {
  const char* sp = strchr(statusLine, ' ');
  return sp ? atoi(sp + 1) : 0;
}

HttpOutcome classifyHttpStatus(int s) {
  if (s >= 200 && s < 300) return HttpOutcome::Success;
  if (s == 401 || s == 403) return HttpOutcome::AuthFailed;
  if (s >= 400 && s < 500 && s != 408 && s != 429) return HttpOutcome::Rejected;
  return HttpOutcome::Retry;
}
