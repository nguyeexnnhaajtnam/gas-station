package vn.gasstation.ingest.application;

import com.fasterxml.jackson.databind.DeserializationFeature;
import com.fasterxml.jackson.databind.JsonNode;
import com.fasterxml.jackson.databind.ObjectMapper;
import com.fasterxml.jackson.databind.ObjectReader;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;
import org.springframework.beans.factory.ObjectProvider;
import org.springframework.beans.factory.annotation.Autowired;
import org.springframework.stereotype.Service;
import vn.gasstation.ingest.domain.DeviceCredential;
import vn.gasstation.ingest.domain.DeviceReconciliation;
import vn.gasstation.ingest.domain.ReconCategory;
import vn.gasstation.ingest.domain.DeviceStatus;
import vn.gasstation.ingest.domain.DeviceTransaction;
import vn.gasstation.ingest.domain.QuarantinedPayload;
import vn.gasstation.ingest.domain.StationBinding;
import vn.gasstation.station.application.StationReferenceResolver;

import java.nio.ByteBuffer;
import java.nio.charset.CharacterCodingException;
import java.nio.charset.CodingErrorAction;
import java.nio.charset.StandardCharsets;
import java.security.MessageDigest;
import java.security.NoSuchAlgorithmException;
import java.time.Clock;
import java.time.LocalDateTime;
import java.time.OffsetDateTime;
import java.time.ZoneOffset;
import java.util.HexFormat;
import java.util.Locale;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;
import java.util.UUID;
import java.util.regex.Pattern;

/**
 * Nhận dữ liệu từ SEENGATE. Nguyên tắc: thiết bị đã xác thực thì KHÔNG BAO GIỜ bị từ chối dữ liệu (không 400) —
 * payload được chuẩn hoá nếu sửa được, nếu không thì lưu nguyên byte vào vùng cách ly trên server.
 * Như vậy HTTP 200 luôn có nghĩa "dữ liệu đã an toàn ở server", thiết bị xoá khỏi thẻ SD được.
 * Chỉ trả 401 khi không xác định được trạm hoặc sai khoá.
 */
@Service
public class IngestService {
    private static final Logger log = LoggerFactory.getLogger(IngestService.class);
    public static final Pattern STATION_CODE = Pattern.compile("^[A-Za-z0-9_]{1,16}$");
    static final int MAX_BODY_BYTES = 64 * 1024;
    static final int MAX_HEARTBEAT_CHARS = 2000;

    private final DeviceCredentialStore credentials;
    private final DeviceTransactionStore transactions;
    private final IngestQuarantineStore quarantine;
    private final DeviceReconciliationStore reconciliations;
    private final ObjectReader json;
    private final Clock clock;
    private final StationReferenceResolver stations;   // null khi không có nguồn trạm (chỉ nhận UUID)
    private final ObjectProvider<AlertChannel> alerts;  // null khi test không truyền (coi như không cấu hình kênh)
    private final DeviceTransactionNormalizer normalizer = new DeviceTransactionNormalizer();

    @Autowired
    public IngestService(DeviceCredentialStore credentials, DeviceTransactionStore transactions,
                         IngestQuarantineStore quarantine, DeviceReconciliationStore reconciliations,
                         ObjectMapper mapper, ObjectProvider<StationReferenceResolver> stations,
                         ObjectProvider<AlertChannel> alerts) {
        this(credentials, transactions, quarantine, reconciliations, mapper, Clock.systemUTC(),
            stations.getIfAvailable(), alerts);
    }

    IngestService(DeviceCredentialStore credentials, DeviceTransactionStore transactions,
                  IngestQuarantineStore quarantine, DeviceReconciliationStore reconciliations, ObjectMapper mapper,
                  Clock clock, StationReferenceResolver stations) {
        this(credentials, transactions, quarantine, reconciliations, mapper, clock, stations, null);
    }

    IngestService(DeviceCredentialStore credentials, DeviceTransactionStore transactions,
                  IngestQuarantineStore quarantine, DeviceReconciliationStore reconciliations, ObjectMapper mapper,
                  Clock clock, StationReferenceResolver stations, ObjectProvider<AlertChannel> alerts) {
        this.stations = stations;
        this.alerts = alerts;
        this.reconciliations = reconciliations;
        this.credentials = credentials;
        this.transactions = transactions;
        this.quarantine = quarantine;
        this.json = mapper.reader().with(DeserializationFeature.USE_BIG_DECIMAL_FOR_FLOATS);
        this.clock = clock;
    }

    /**
     * @param stationHeader X-Station-Id (firmware mới gửi). Ưu tiên header để payload hỏng vẫn xác thực được
     *                      — nếu không, một file hỏng trên SD sẽ bị 401 mãi và chặn cả hàng đợi.
     */
    public IngestOutcome ingest(String apiKey, String stationHeader, byte[] raw) {
        byte[] body = raw == null ? new byte[0] : raw;
        var notes = new ArrayList<String>();
        String text = decode(body, notes);
        JsonNode node = parse(text);
        String station = resolveStation(stationHeader, node);
        authenticate(station, apiKey);
        credentials.touch(station);

        if (body.length > MAX_BODY_BYTES) return quarantine(station, body, "body too large: " + body.length + " bytes");
        if (body.length == 0) return quarantine(station, body, "empty body");
        if (node == null) return quarantine(station, body, "invalid JSON");

        var result = normalizer.normalize(station, node, clock.instant());
        if (result instanceof DeviceTransactionNormalizer.Rejected rejected) {
            return quarantine(station, body, rejected.reason());
        }
        var accepted = (DeviceTransactionNormalizer.Accepted) result;
        notes.addAll(accepted.notes());
        DeviceTransaction tx = accepted.transaction();
        String noteText = notes.isEmpty() ? null : String.join("; ", notes);

        if (transactions.insertIfAbsent(tx, noteText, noteText == null ? null : body)) {
            if (noteText == null) log.info("event=ingest.stored station={} txId={}", station, tx.deviceTxId());
            else log.info("event=ingest.stored_normalized station={} txId={} notes=\"{}\"", station, tx.deviceTxId(), noteText);
            if (tx.gapFill()) alertGapFill(tx);
            return new IngestOutcome(IngestResult.STORED, tx.deviceTxId(), List.copyOf(notes), null);
        }
        transactions.find(tx.deviceTxId())
            .filter(existing -> !existing.sameSaleAs(tx))
            .ifPresent(existing -> log.warn("event=ingest.txid_conflict station={} txId={} "
                    + "storedAmount={} receivedAmount={} - device reused a transaction id, new sale NOT stored",
                station, tx.deviceTxId(), existing.amount(), tx.amount()));
        return new IngestOutcome(IngestResult.DUPLICATE, tx.deviceTxId(), List.copyOf(notes), null);
    }

    /** Heartbeat định kỳ của thiết bị: số giao dịch đang chờ, số trong /BAD, phiên bản firmware. */
    public void heartbeat(String apiKey, String stationHeader, byte[] raw) {
        byte[] body = raw == null ? new byte[0] : raw;
        String text = decode(body, new ArrayList<>());
        JsonNode node = parse(text);
        String station = resolveStation(stationHeader, node);
        authenticate(station, apiKey);
        String fw = node == null ? null : DeviceTransactionNormalizer.clean(node.path("fw").asText(null));
        Integer queued = intField(node, "queued");
        Integer bad = intField(node, "bad");
        String stored = text.length() > MAX_HEARTBEAT_CHARS ? text.substring(0, MAX_HEARTBEAT_CHARS) : text;
        credentials.recordHeartbeat(station, fw == null ? null : fw.substring(0, Math.min(fw.length(), 32)),
            queued, bad, stored.replace("\u0000", ""));
        if (bad != null && bad > 0) {
            log.warn("event=device.badq station={} bad={} queued={} - device holds transactions it could not deliver",
                station, bad, queued);
        }
    }

    /**
     * Biên bản đối soát lớp 4 (thiết bị chỉ gửi khi LỆCH hoặc đồng hồ tổng RESET). Cùng nguyên tắc với giao dịch:
     * thiết bị đã xác thực luôn nhận 200 — JSON hỏng thì cách ly nguyên byte; trường thiếu/sai kiểu thì để null.
     * Trùng reconId (thiết bị gửi lại) -> DUPLICATE, không ghi đè.
     */
    public IngestOutcome reconciliation(String apiKey, String stationHeader, byte[] raw) {
        byte[] body = raw == null ? new byte[0] : raw;
        var notes = new ArrayList<String>();
        String text = decode(body, notes);
        JsonNode node = parse(text);
        String station = resolveStation(stationHeader, node);
        authenticate(station, apiKey);
        credentials.touch(station);

        if (body.length > MAX_BODY_BYTES) return quarantine(station, body, "reconciliation: body too large: " + body.length + " bytes");
        if (node == null || !node.isObject()) return quarantine(station, body, "reconciliation: invalid JSON");

        String status = DeviceTransactionNormalizer.clean(node.path("status").asText(null));
        status = status == null ? null : status.toUpperCase(Locale.ROOT);
        if (status == null || !status.matches("[A-Z_]{1,16}")) {
            notes.add("status missing/invalid -> UNKNOWN");
            status = "UNKNOWN";
        }
        String reconId = DeviceTransactionNormalizer.clean(node.path("reconId").asText(null));
        if (reconId == null || reconId.length() > 96) {
            notes.add("reconId missing/too long -> content hash");
            reconId = station + "-H" + sha256(body).substring(0, 32);
        }
        String dispenser = DeviceTransactionNormalizer.clean(node.path("dispenser").asText(null));
        if (dispenser != null && dispenser.length() > 8) dispenser = dispenser.substring(0, 8);
        Long totalDecimals = longField(node, "totalDecimals");
        Long diffMl = longField(node, "diffMl");

        var r = new DeviceReconciliation(0, station, reconId, dispenser, status, ReconCategory.of(status, diffMl),
            longField(node, "windowIndex"), boolField(node, "afterReboot"), boolField(node, "forced"),
            longField(node, "meterMl"), longField(node, "recordedMl"), diffMl,
            toInt(longField(node, "sales")), longField(node, "counterDelta"),
            longField(node, "totalStart"), longField(node, "totalEnd"), toInt(totalDecimals),
            timeField(node, "from"), timeField(node, "to"), null, false, null, null, null);
        String stored = text.replace("\u0000", "");
        if (!reconciliations.insertIfAbsent(r, stored)) {
            return new IngestOutcome(IngestResult.DUPLICATE, reconId, List.copyOf(notes), null);
        }
        switch (r.category()) {
            case MISSING -> log.warn("event=device.recon_missing station={} dispenser={} status={} meterMl={} recordedMl={} "
                    + "diffMl={} sales={} counterDelta={} afterReboot={} from={} to={} - URGENT: meter ran more than recorded "
                    + "sales, transactions (money) likely missing", station, dispenser, status, r.meterMl(), r.recordedMl(),
                r.diffMl(), r.sales(), r.counterDelta(), r.afterReboot(), r.windowFrom(), r.windowTo());
            case EXCESS -> log.warn("event=device.recon_excess station={} dispenser={} status={} meterMl={} recordedMl={} "
                    + "diffMl={} sales={} - recorded more than meter (double count or wrong totalizer assumption)",
                station, dispenser, status, r.meterMl(), r.recordedMl(), r.diffMl(), r.sales());
            case REVIEW -> log.warn("event=device.recon_review station={} dispenser={} status={} totalStart={} totalEnd={} "
                    + "- meter reset or unknown status, needs review", station, dispenser, status, r.totalStart(), r.totalEnd());
            case OK -> log.info("event=device.recon_ok station={} dispenser={} reconId={} meterMl={}",
                station, dispenser, reconId, r.meterMl());
        }
        return new IngestOutcome(IngestResult.STORED, reconId, List.copyOf(notes), null);
    }

    public List<DeviceReconciliation> reconciliations(String stationCode, int limit) {
        return reconciliations.list(stationCode, limit);
    }

    /** Người vận hành đã kiểm tra biên bản đối soát -> tắt cảnh báo RECON_*. Ghi ai, lúc nào, ghi chú. */
    public void resolveReconciliation(String stationCode, long id, String by, String note) {
        if (!reconciliations.resolve(stationCode, id, by, trimNote(note))) {
            throw new RecordNotFoundException("reconciliation", stationCode, id);
        }
        log.info("event=device.recon_resolved station={} id={} by={}", stationCode, id, by);
    }

    /** Payload cách ly đã được xử lý tay (nhập lại / bỏ) -> tắt cảnh báo SERVER_QUARANTINE / RECON_QUARANTINE. */
    public void resolveQuarantine(String stationCode, long id, String by, String note) {
        if (!quarantine.resolve(stationCode, id, by, trimNote(note))) {
            throw new RecordNotFoundException("quarantined payload", stationCode, id);
        }
        log.info("event=ingest.quarantine_resolved station={} id={} by={}", stationCode, id, by);
    }

    private static String trimNote(String note) {
        String n = DeviceTransactionNormalizer.clean(note);
        return n == null ? null : n.substring(0, Math.min(n.length(), 1000));
    }

    /**
     * Registers a station or rotates its key. Returns the plain key — shown once, never stored.
     * {@code stationRef} (tuỳ chọn) gắn luôn trạm — phải kiểm chứng được với danh sách trạm thật, nếu không thì
     * từ chối TRƯỚC khi tạo key. Bỏ trống thì giữ nguyên trạm đã gắn trước đó.
     */
    public String register(String stationCode, String stationRef) {
        if (stationCode == null || !STATION_CODE.matcher(stationCode).matches()) {
            throw new IngestRejectedException("stationCode must match " + STATION_CODE.pattern());
        }
        StationBinding binding = stationRef == null || stationRef.isBlank() ? null : resolveBinding(stationCode, stationRef, false);
        String key = ApiKeys.generate();
        credentials.save(new DeviceCredential(stationCode, ApiKeys.hash(key), null, true));
        if (binding != null) credentials.bindStation(binding);
        log.info("event=device.registered station={} stationRef={}", stationCode, binding == null ? "-" : binding.stationRef());
        return key;
    }

    /**
     * Gắn thiết bị vào trạm SeenPro (Station.id hoặc tài khoản trạm) — KHÔNG đổi apiKey, thiết bị đang chạy không bị ảnh hưởng.
     * Giao dịch cũ của thiết bị hiện ngay ở màn hình trạm (ghép lúc đọc). {@code stationRef} rỗng = gỡ.
     *
     * <p>Kiểm chứng với danh sách trạm thật: khớp -> verified=true. Không khớp / không đọc được danh sách ->
     * {@link StationVerificationException}, trừ khi {@code force} (trạm chưa có trên SeenPro, SeenPro đang lỗi):
     * khi đó gắn với verified=false và thiết bị mang cảnh báo STATION_REF_UNVERIFIED cho tới khi gắn lại thành công.
     */
    public StationBinding bindStation(String stationCode, String stationRef, boolean force) {
        if (credentials.find(stationCode).isEmpty()) throw new DeviceNotFoundException(stationCode);
        StationBinding binding = stationRef == null || stationRef.isBlank()
            ? new StationBinding(stationCode, null, null, null, false)
            : resolveBinding(stationCode, stationRef, force);
        if (!credentials.bindStation(binding)) throw new DeviceNotFoundException(stationCode);
        if (binding.stationRef() != null && !binding.verified()) {
            log.warn("event=device.station_bound_unverified station={} stationRef={} stationAccount={} - forced, not in station list",
                stationCode, binding.stationRef(), binding.stationRefCode());
        } else {
            log.info("event=device.station_bound station={} stationRef={} stationAccount={} verified={}",
                stationCode, binding.stationRef(), binding.stationRefCode(), binding.verified());
        }
        return binding;
    }

    private StationBinding resolveBinding(String stationCode, String stationRef, boolean force) {
        String value = stationRef.trim();
        if (stations == null) {   // không có nguồn trạm để đối chiếu
            if (!force) throw new StationVerificationException(StationVerificationException.Reason.SOURCE_UNAVAILABLE,
                "no station source configured to verify '" + value + "'; resend with force=true to bind a Station.id unverified");
            try {
                return new StationBinding(stationCode, UUID.fromString(value).toString(), null, null, false);
            } catch (IllegalArgumentException e) {
                throw new IngestRejectedException("stationRef must be a Station.id (UUID) when no station source is configured");
            }
        }
        var lookup = stations.lookup(value);
        if (lookup instanceof StationReferenceResolver.Found found) {
            var s = found.station();
            return new StationBinding(stationCode, s.id(), s.code(), s.name(), true);
        }
        if (!force) {
            if (lookup instanceof StationReferenceResolver.NotFound nf) {
                throw new StationVerificationException(StationVerificationException.Reason.NOT_FOUND,
                    "station '" + value + "' not found among " + nf.stationsChecked()
                        + " SeenPro stations (account is case-sensitive); resend with force=true to bind anyway");
            }
            throw new StationVerificationException(StationVerificationException.Reason.SOURCE_UNAVAILABLE,
                "cannot read SeenPro station list (" + ((StationReferenceResolver.Unavailable) lookup).reason()
                    + "); log in again or resend with force=true to bind unverified");
        }
        var derived = stations.derive(value)
            .orElseThrow(() -> new IngestRejectedException("cannot derive a station id from '" + value + "'"));
        return new StationBinding(stationCode, derived.id(), derived.code(), null, false);
    }

    public List<DeviceStatus> devices() { return credentials.statuses(); }

    public List<DeviceTransaction> recent(String stationCode, int limit) {
        return transactions.recent(stationCode, limit);
    }

    public List<QuarantinedPayload> quarantined(String stationCode, int limit) {
        return quarantine.list(stationCode, limit);
    }

    /**
     * Giao dịch BÙ (CLAUDE.md §14 mục 12/14.13): thiết bị tự suy ra số tiền từ chênh đồng hồ tổng thay vì đọc
     * được từ màn hình trụ — đáng để người vận hành biết NGAY (không đợi tổng hợp 15 phút như
     * {@link DeviceAlertMonitor}), vì đây là dấu hiệu lớp 3 (đọc màn hình) vừa bị lỡ một lần, dù tiền không mất.
     * Gửi thẳng qua {@link AlertChannel} nếu đã cấu hình; lỗi gửi chỉ còn lại ở log (không chặn việc lưu giao dịch).
     */
    private void alertGapFill(DeviceTransaction tx) {
        log.warn("event=device.gap_fill station={} txId={} dispenser={} amount={} volume={} reason={} "
                + "- tiền đã được bù qua chênh đồng hồ tổng (khong doc duoc man hinh tru)",
            tx.stationCode(), tx.deviceTxId(), tx.dispenser(), tx.amount(), tx.volume(), tx.gapReason());
        AlertChannel ch = alerts == null ? null : alerts.getIfAvailable();
        if (ch == null) return;
        String text = String.format(Locale.ROOT,
            "⚠️ Giao dịch BÙ — trạm %s, trụ %s%n%d đ · %s L · lý do: %s%n(đọc màn hình trụ bị lỡ, đã bù qua đồng hồ tổng — không mất tiền)",
            tx.stationCode(), tx.dispenser(), tx.amount().longValue(), tx.volume().toPlainString(),
            tx.gapReason() == null ? "?" : tx.gapReason());
        ch.send(text);
    }

    private IngestOutcome quarantine(String station, byte[] body, String reason) {
        byte[] kept = body.length > MAX_BODY_BYTES ? Arrays.copyOf(body, MAX_BODY_BYTES) : body;
        long id = quarantine.save(station, reason, kept);
        log.warn("event=ingest.quarantined station={} id={} reason=\"{}\" - payload kept on server, needs manual review",
            station, id, reason);
        return new IngestOutcome(IngestResult.QUARANTINED, null, List.of(reason), id);
    }

    private void authenticate(String stationCode, String apiKey) {
        boolean ok = stationCode != null && credentials.find(stationCode)
            .filter(DeviceCredential::enabled)
            .filter(c -> ApiKeys.matches(apiKey, c.apiKeyHash()))
            .isPresent();
        if (!ok) {
            log.warn("event=ingest.auth_rejected station={}", stationCode);
            throw new DeviceAuthenticationException();
        }
    }

    private static String resolveStation(String header, JsonNode node) {
        String h = DeviceTransactionNormalizer.clean(header);
        if (h != null) return h;
        if (node == null || !node.isObject()) return null;
        String s = node.path("stationId").asText(null);
        if (s == null) s = node.path("stationCode").asText(null);
        return DeviceTransactionNormalizer.clean(s);
    }

    /** UTF-8; byte lỗi (ANSI/TCVN3 từ thẻ SD) -> U+FFFD thay vì từ chối. */
    private static String decode(byte[] body, List<String> notes) {
        try {
            return StandardCharsets.UTF_8.newDecoder()
                .onMalformedInput(CodingErrorAction.REPORT).onUnmappableCharacter(CodingErrorAction.REPORT)
                .decode(ByteBuffer.wrap(body)).toString();
        } catch (CharacterCodingException e) {
            notes.add("invalid UTF-8 bytes replaced");
            return new String(body, StandardCharsets.UTF_8);
        }
    }

    private JsonNode parse(String text) {
        if (text.isBlank()) return null;
        try {
            return json.readTree(text);
        } catch (Exception e) {
            return null;
        }
    }

    private static Long longField(JsonNode node, String field) {
        JsonNode v = node.get(field);
        if (v == null || !(v.isNumber() || v.isTextual())) return null;
        try {
            return new java.math.BigDecimal(v.asText().trim()).longValueExact();
        } catch (ArithmeticException | NumberFormatException e) {
            return null;
        }
    }

    private static Boolean boolField(JsonNode node, String field) {
        JsonNode v = node.get(field);
        if (v == null || v.isNull()) return null;
        if (v.isBoolean()) return v.booleanValue();
        String s = v.asText().trim();
        return "true".equalsIgnoreCase(s) || "1".equals(s) ? Boolean.TRUE : "false".equalsIgnoreCase(s) || "0".equals(s) ? Boolean.FALSE : null;
    }

    private static Integer toInt(Long v) {
        return v == null || v > Integer.MAX_VALUE || v < Integer.MIN_VALUE ? null : v.intValue();
    }

    private static OffsetDateTime timeField(JsonNode node, String field) {
        String s = DeviceTransactionNormalizer.clean(node.path(field).asText(null));
        if (s == null) return null;
        try {
            return OffsetDateTime.parse(s);
        } catch (Exception e) {
            try {
                return LocalDateTime.parse(s).atOffset(ZoneOffset.ofHours(7));   // RTC giữ giờ Việt Nam
            } catch (Exception ignored) {
                return null;
            }
        }
    }

    private static String sha256(byte[] data) {
        try {
            return HexFormat.of().formatHex(MessageDigest.getInstance("SHA-256").digest(data));
        } catch (NoSuchAlgorithmException e) {
            throw new IllegalStateException(e);
        }
    }

    private static Integer intField(JsonNode node, String field) {
        if (node == null) return null;
        JsonNode v = node.get(field);
        if (v == null || !(v.isNumber() || v.isTextual())) return null;
        try {
            return Integer.valueOf(v.asText().trim());
        } catch (NumberFormatException e) {
            return null;
        }
    }
}
