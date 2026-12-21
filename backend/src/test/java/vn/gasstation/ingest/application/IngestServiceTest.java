package vn.gasstation.ingest.application;

import com.fasterxml.jackson.databind.ObjectMapper;
import org.junit.jupiter.api.BeforeEach;
import org.junit.jupiter.api.Test;
import org.springframework.beans.factory.ObjectProvider;
import vn.gasstation.ingest.domain.DeviceCredential;
import vn.gasstation.ingest.domain.DeviceReconciliation;
import vn.gasstation.ingest.domain.ReconCategory;
import vn.gasstation.ingest.domain.DeviceStatus;
import vn.gasstation.ingest.domain.DeviceTransaction;
import vn.gasstation.ingest.domain.QuarantinedPayload;
import vn.gasstation.ingest.domain.StationBinding;
import vn.gasstation.station.application.StationReferenceResolver;

import java.nio.charset.StandardCharsets;
import java.time.Clock;
import java.time.Instant;
import java.time.ZoneOffset;
import java.util.*;

import static org.assertj.core.api.Assertions.assertThat;
import static org.assertj.core.api.Assertions.assertThatThrownBy;

class IngestServiceTest {
    private final Map<String, DeviceCredential> creds = new HashMap<>();
    private final Map<String, DeviceTransaction> txs = new LinkedHashMap<>();
    private final Map<String, String> notes = new HashMap<>();
    private final List<String> quarantined = new ArrayList<>();
    private final Map<String, Integer> badReported = new HashMap<>();
    private final Map<String, StationBinding> bindings = new HashMap<>();
    private final Map<String, DeviceReconciliation> recons = new LinkedHashMap<>();
    private final List<String> resolvedRecon = new ArrayList<>();
    private final List<String> sentAlerts = new ArrayList<>();
    private IngestService service;
    private String key;

    @BeforeEach
    void setUp() {
        DeviceCredentialStore credentialStore = new DeviceCredentialStore() {
            public Optional<DeviceCredential> find(String code) { return Optional.ofNullable(creds.get(code)); }
            public void save(DeviceCredential c) { creds.put(c.stationCode(), c); }
            public boolean bindStation(StationBinding b) {
                if (!creds.containsKey(b.stationCode())) return false;
                bindings.put(b.stationCode(), b);
                return true;
            }
            public void touch(String code) {}
            public void recordHeartbeat(String code, String fw, Integer q, Integer bad, String raw) { badReported.put(code, bad); }
            public List<DeviceStatus> statuses() { return List.of(); }
        };
        DeviceTransactionStore txStore = new DeviceTransactionStore() {
            public boolean insertIfAbsent(DeviceTransaction t, String n, byte[] raw) {
                if (txs.putIfAbsent(t.deviceTxId(), t) != null) return false;
                notes.put(t.deviceTxId(), n);
                return true;
            }
            public Optional<DeviceTransaction> find(String id) { return Optional.ofNullable(txs.get(id)); }
            public List<DeviceTransaction> recent(String code, int limit) { return List.copyOf(txs.values()); }
        };
        IngestQuarantineStore quarantineStore = new IngestQuarantineStore() {
            public long save(String code, String reason, byte[] raw) { quarantined.add(reason); return quarantined.size(); }
            public List<QuarantinedPayload> list(String code, int limit) { return List.of(); }
            public boolean resolve(String code, long id, String by, String note) { return id >= 1 && id <= quarantined.size(); }
        };
        DeviceReconciliationStore reconStore = new DeviceReconciliationStore() {
            public boolean insertIfAbsent(DeviceReconciliation r, String raw) {
                return recons.putIfAbsent(r.stationCode() + "|" + r.reconId(), r) == null;
            }
            public List<DeviceReconciliation> list(String code, int limit) { return List.copyOf(recons.values()); }
            public boolean resolve(String code, long id, String by, String note) {
                resolvedRecon.add(code + "|" + id + "|" + by + "|" + note);
                return id == 1;
            }
        };
        AlertChannel alertChannel = text -> { sentAlerts.add(text); return true; };
        ObjectProvider<AlertChannel> alertProvider = new ObjectProvider<>() {
            @Override public AlertChannel getIfAvailable() { return alertChannel; }
        };
        service = new IngestService(credentialStore, txStore, quarantineStore, reconStore, new ObjectMapper(),
            Clock.fixed(Instant.parse("2026-12-04T13:00:00Z"), ZoneOffset.UTC),
            new StationReferenceResolver() {
                // "toanstore" có trong danh sách thật; "down" = SeenPro không đọc được; còn lại = không có
                public Lookup lookup(String v) {
                    if (v.equals("toanstore")) return new Found(new StationIdentity("uuid-of-toanstore", v, "Cua hang Toan", true));
                    if (v.equals("down")) return new Unavailable("session expired");
                    return new NotFound(12);
                }
                public Optional<StationIdentity> derive(String v) { return Optional.of(new StationIdentity("derived-" + v, v, null, false)); }
            }, alertProvider);
        key = service.register("ST01", null);
    }

    private static byte[] body(String station, String txId, String amount) {
        return ("{\"stationId\":\"" + station + "\",\"dispenser\":\"01\",\"pumpCode\":\"000123\",\"deviceTxId\":\"" + txId
            + "\",\"fuelType\":\"DO 0,001S-V\",\"unitPrice\":18600,\"volume\":6.45,\"amount\":" + amount
            + ",\"finishedAt\":\"2026-12-04T01:11:00+07:00\"}").getBytes(StandardCharsets.UTF_8);
    }

    private IngestResult ingest(String k, String header, byte[] b) { return service.ingest(k, header, b).result(); }

    @Test
    void storesThenTreatsRepeatAsDuplicate() {
        assertThat(ingest(key, "ST01", body("ST01", "ST01-01-000123", "120000"))).isEqualTo(IngestResult.STORED);
        assertThat(ingest(key, "ST01", body("ST01", "ST01-01-000123", "120000"))).isEqualTo(IngestResult.DUPLICATE);
        assertThat(txs).hasSize(1);
        assertThat(notes.get("ST01-01-000123")).as("clean payload has no notes").isNull();
    }

    @Test
    void conflictingDuplicateDoesNotOverwrite() {
        ingest(key, "ST01", body("ST01", "ST01-01-000123", "120000"));
        assertThat(ingest(key, "ST01", body("ST01", "ST01-01-000123", "50000"))).isEqualTo(IngestResult.DUPLICATE);
        assertThat(txs.get("ST01-01-000123").amount()).isEqualByComparingTo("120000");
    }

    // ---------- Giao dịch BÙ (firmware 0.7.0+, CLAUDE.md §14 mục 12/14.13) ----------
    private static byte[] gapFillBody(String txId, String amount, String reason) {
        return ("{\"stationId\":\"ST01\",\"dispenser\":\"01\",\"pumpCode\":\"000124\",\"deviceTxId\":\"" + txId
            + "\",\"fuelType\":\"DO 0,001S-V\",\"unitPrice\":18600,\"volume\":6.45,\"amount\":" + amount
            + ",\"gapFill\":true,\"gapReason\":\"" + reason + "\"}").getBytes(StandardCharsets.UTF_8);
    }

    @Test
    void gapFillTransactionSendsAlertImmediatelyNotJustDigest() {
        assertThat(ingest(key, "ST01", gapFillBody("ST01-01-900001", "120000", "immediate"))).isEqualTo(IngestResult.STORED);
        assertThat(sentAlerts).hasSize(1);
        assertThat(sentAlerts.get(0)).contains("BÙ", "ST01", "120000", "immediate");
        assertThat(txs.get("ST01-01-900001").gapFill()).isTrue();

        // Giao dịch THƯỜNG không kích cảnh báo gap-fill.
        ingest(key, "ST01", body("ST01", "ST01-01-900002", "1"));
        assertThat(sentAlerts).as("normal sale does not trigger the gap-fill alert").hasSize(1);
    }

    @Test
    void gapFillDuplicateDoesNotReAlert() {
        ingest(key, "ST01", gapFillBody("ST01-01-900001", "120000", "boot"));
        assertThat(ingest(key, "ST01", gapFillBody("ST01-01-900001", "120000", "boot"))).isEqualTo(IngestResult.DUPLICATE);
        assertThat(sentAlerts).as("gửi lại cùng txId không báo động lần 2").hasSize(1);
    }

    @Test
    void gapFillAndNormalSaleNeverMergeEvenForSamePump() {
        // Cùng 1 trụ (dispenser=01, pumpCode=000123), 2 seq KHÁC NHAU (txid khác nhau theo thiết kế firmware:
        // seq dùng chung bộ đếm cho cả 2 loại) -> phải là 2 dòng riêng biệt, không giao dịch nào "biến mất".
        assertThat(ingest(key, "ST01", body("ST01", "ST01-01-000123", "60000"))).isEqualTo(IngestResult.STORED);
        assertThat(ingest(key, "ST01", gapFillBody("ST01-01-000124", "80000", "immediate"))).isEqualTo(IngestResult.STORED);
        assertThat(txs).hasSize(2);
        assertThat(txs.get("ST01-01-000123").gapFill()).isFalse();
        assertThat(txs.get("ST01-01-000124").gapFill()).isTrue();
        assertThat(txs.get("ST01-01-000124").amount()).isEqualByComparingTo("80000");
    }

    @Test
    void stationFromBodyWhenNoHeader() {
        assertThat(ingest(key, null, body("ST01", "ST01-01-1", "1"))).isEqualTo(IngestResult.STORED);
    }

    @Test
    void rejectsWrongMissingOrForeignKeyAndUnknownStation() {
        String otherKey = service.register("ST02", null);
        assertThatThrownBy(() -> ingest("wrong", "ST01", body("ST01", "ST01-01-1", "1"))).isInstanceOf(DeviceAuthenticationException.class);
        assertThatThrownBy(() -> ingest(null, "ST01", body("ST01", "ST01-01-1", "1"))).isInstanceOf(DeviceAuthenticationException.class);
        assertThatThrownBy(() -> ingest(otherKey, "ST01", body("ST01", "ST01-01-1", "1"))).isInstanceOf(DeviceAuthenticationException.class);
        assertThatThrownBy(() -> ingest(key, "NOPE", body("NOPE", "NOPE-01-1", "1"))).isInstanceOf(DeviceAuthenticationException.class);
        assertThatThrownBy(() -> ingest(key, null, "garbage".getBytes())).as("no header and unreadable body")
            .isInstanceOf(DeviceAuthenticationException.class);
        assertThat(txs).isEmpty();
        assertThat(quarantined).isEmpty();
    }

    @Test
    void headerStationWinsOverBodyStation() {
        String otherKey = service.register("ST02", null);
        // ST02 xác thực đúng nhưng body ghi ST01 -> lưu cho ST02, không ghi được dữ liệu sang trạm khác
        assertThat(service.ingest(otherKey, "ST02", body("ST01", "ST01-01-9", "1")).deviceTxId()).isEqualTo("ST02-ST01-01-9");
        assertThat(txs.get("ST02-ST01-01-9").stationCode()).isEqualTo("ST02");
    }

    @Test
    void rejectsDisabledDevice() {
        creds.put("ST01", new DeviceCredential("ST01", ApiKeys.hash(key), null, false));
        assertThatThrownBy(() -> ingest(key, "ST01", body("ST01", "ST01-01-1", "1"))).isInstanceOf(DeviceAuthenticationException.class);
    }

    @Test
    void invalidUtf8IsRepairedNotRejected() {
        byte[] ansi = "{\"dispenser\":\"01\",\"pumpCode\":\"7\",\"fuelType\":\"Xáng\",\"unitPrice\":20000,\"volume\":1,\"amount\":20000}"
            .getBytes(StandardCharsets.ISO_8859_1);   // 0xE1 đơn lẻ = UTF-8 hỏng
        var outcome = service.ingest(key, "ST01", ansi);
        assertThat(outcome.result()).isEqualTo(IngestResult.STORED);
        assertThat(txs.get("ST01-01-7").fuelType()).isEqualTo("X�ng");
        assertThat(notes.get("ST01-01-7")).contains("invalid UTF-8");
    }

    @Test
    void unrecoverablePayloadsAreQuarantinedNotLost() {
        assertThat(ingest(key, "ST01", "{not json".getBytes())).isEqualTo(IngestResult.QUARANTINED);
        assertThat(ingest(key, "ST01", new byte[0])).isEqualTo(IngestResult.QUARANTINED);
        assertThat(ingest(key, "ST01", "{\"pumpCode\":\"1\",\"volume\":1}".getBytes())).isEqualTo(IngestResult.QUARANTINED);
        assertThat(ingest(key, "ST01", new byte[IngestService.MAX_BODY_BYTES + 1])).isEqualTo(IngestResult.QUARANTINED);
        assertThat(quarantined).containsExactly("invalid JSON", "empty body", "amount missing or not a number",
            "body too large: " + (IngestService.MAX_BODY_BYTES + 1) + " bytes");
        assertThat(txs).isEmpty();
    }

    @Test
    void heartbeatRecordsBadCount() {
        service.heartbeat(key, "ST01", "{\"fw\":\"0.2.0\",\"queued\":3,\"bad\":2}".getBytes());
        assertThat(badReported).containsEntry("ST01", 2);
        assertThatThrownBy(() -> service.heartbeat("wrong", "ST01", "{}".getBytes())).isInstanceOf(DeviceAuthenticationException.class);
    }

    @Test
    void bindingStationKeepsApiKeyAndSurvivesKeyRotation() {
        var b = service.bindStation("ST01", "toanstore", false);
        assertThat(b.stationRef()).isEqualTo("uuid-of-toanstore");
        assertThat(b.stationRefCode()).isEqualTo("toanstore");
        assertThat(b.verified()).isTrue();
        assertThat(ingest(key, "ST01", body("ST01", "ST01-01-1", "1"))).as("key unchanged").isEqualTo(IngestResult.STORED);

        service.register("ST01", null);   // xoay key, không truyền trạm -> không gỡ trạm
        assertThat(bindings.get("ST01").stationRef()).isEqualTo("uuid-of-toanstore");

        assertThat(service.bindStation("ST01", "", false).stationRef()).as("blank = unbind").isNull();
        assertThatThrownBy(() -> service.bindStation("NOPE", "toanstore", false)).isInstanceOf(DeviceNotFoundException.class);
    }

    @Test
    void unknownStationIsRejectedUnlessForced() {
        assertThatThrownBy(() -> service.bindStation("ST01", "TOANSTORE", false))
            .isInstanceOfSatisfying(StationVerificationException.class,
                e -> assertThat(e.reason()).isEqualTo(StationVerificationException.Reason.NOT_FOUND));
        assertThat(bindings).as("nothing bound on rejection").doesNotContainKey("ST01");

        var forced = service.bindStation("ST01", "newstation", true);
        assertThat(forced.verified()).isFalse();
        assertThat(forced.stationRef()).isEqualTo("derived-newstation");
    }

    @Test
    void unreachableSeenProIsRejectedUnlessForced() {
        assertThatThrownBy(() -> service.bindStation("ST01", "down", false))
            .isInstanceOfSatisfying(StationVerificationException.class,
                e -> assertThat(e.reason()).isEqualTo(StationVerificationException.Reason.SOURCE_UNAVAILABLE));
        assertThat(service.bindStation("ST01", "down", true).verified()).isFalse();
    }

    @Test
    void registerWithUnknownStationFailsBeforeIssuingKey() {
        assertThatThrownBy(() -> service.register("ST05", "nope")).isInstanceOf(StationVerificationException.class);
        assertThat(creds).doesNotContainKey("ST05");
        service.register("ST05", "toanstore");
        assertThat(bindings.get("ST05").verified()).isTrue();
    }

    @Test
    void reRegisterRotatesKey() {
        String rotated = service.register("ST01", "toanstore");
        assertThat(rotated).isNotEqualTo(key).startsWith("sg_");
        assertThatThrownBy(() -> ingest(key, "ST01", body("ST01", "ST01-01-1", "1"))).isInstanceOf(DeviceAuthenticationException.class);
        assertThat(ingest(rotated, "ST01", body("ST01", "ST01-01-1", "1"))).isEqualTo(IngestResult.STORED);
    }

    @Test
    void rejectsStationCodeThatWouldBreakTxIdFormat() {
        assertThatThrownBy(() -> service.register("ST-01", null)).isInstanceOf(IngestRejectedException.class);
        assertThatThrownBy(() -> service.register("", null)).isInstanceOf(IngestRejectedException.class);
    }

    @Test
    void keyHashIsStable() {
        assertThat(ApiKeys.matches(key, ApiKeys.hash(key))).isTrue();
        assertThat(ApiKeys.matches(key + "x", ApiKeys.hash(key))).isFalse();
        assertThat(creds.get("ST01").apiKeyHash()).hasSize(64).doesNotContain(key);
    }

    // ---------- đối soát lớp 4 ----------
    // Đúng byte firmware 0.4.0 gửi (firmware/test/test_logic.cpp recon_json_format, đổi trạm)
    private static final String RECON = "{\"stationId\":\"ST01\",\"dispenser\":\"01\",\"reconId\":\"ST01-01-W7\",\"windowIndex\":7,"
        + "\"status\":\"MISSING\",\"totalStart\":12345678,\"totalEnd\":12347081,\"totalDecimals\":2,"
        + "\"meterMl\":14030,\"recordedMl\":12031,\"diffMl\":1999,\"sales\":2,\"counterDelta\":null,"
        + "\"afterReboot\":false,\"forced\":false,"
        + "\"from\":\"2026-12-04T20:00:00+07:00\",\"to\":\"2026-12-04T20:15:00+07:00\"}";

    private DeviceReconciliation only() { return recons.values().iterator().next(); }

    @Test
    void reconciliationFromFirmwareIsStoredAndDeduplicated() {
        var first = service.reconciliation(key, "ST01", RECON.getBytes(StandardCharsets.UTF_8));
        assertThat(first.result()).isEqualTo(IngestResult.STORED);
        assertThat(first.deviceTxId()).isEqualTo("ST01-01-W7");
        var r = only();
        assertThat(r.status()).isEqualTo("MISSING");
        assertThat(r.category()).isEqualTo(ReconCategory.MISSING);
        assertThat(r.windowIndex()).isEqualTo(7L);
        assertThat(r.afterReboot()).isFalse();
        assertThat(r.forced()).isFalse();
        assertThat(r.diffMl()).isEqualTo(1999L);
        assertThat(r.sales()).isEqualTo(2);
        assertThat(r.counterDelta()).isNull();
        assertThat(r.windowTo()).hasToString("2026-12-04T20:15+07:00");

        var again = service.reconciliation(key, "ST01", RECON.getBytes(StandardCharsets.UTF_8));
        assertThat(again.result()).isEqualTo(IngestResult.DUPLICATE);
        assertThat(recons).hasSize(1);
    }

    @Test
    void sameNumbersInNextWindowAreANewReport() {   // khoá = windowIndex, không phải số liệu
        service.reconciliation(key, "ST01", RECON.getBytes(StandardCharsets.UTF_8));
        var next = RECON.replace("W7", "W8").replace("\"windowIndex\":7", "\"windowIndex\":8");
        assertThat(service.reconciliation(key, "ST01", next.getBytes(StandardCharsets.UTF_8)).result()).isEqualTo(IngestResult.STORED);
        assertThat(recons).hasSize(2);
    }

    @Test
    void directionIsKeptPerStatus() {
        service.reconciliation(key, "ST01", RECON.replace("MISSING", "DOWNTIME_GAP").replace("\"afterReboot\":false", "\"afterReboot\":true")
            .getBytes(StandardCharsets.UTF_8));
        assertThat(only().category()).isEqualTo(ReconCategory.MISSING);
        assertThat(only().afterReboot()).isTrue();
        recons.clear();
        service.reconciliation(key, "ST01", RECON.replace("MISSING", "EXCESS").replace("1999", "-5000").getBytes(StandardCharsets.UTF_8));
        assertThat(only().category()).isEqualTo(ReconCategory.EXCESS);
        recons.clear();
        service.reconciliation(key, "ST01", RECON.replace("MISSING", "OK").getBytes(StandardCharsets.UTF_8));
        assertThat(only().category()).isEqualTo(ReconCategory.OK);
        assertThat(only().isIssue()).isFalse();
    }

    @Test
    void legacyMismatchFromFirmware030UsesSignOfDiff() {
        assertThat(ReconCategory.of("MISMATCH", 1999L)).isEqualTo(ReconCategory.MISSING);
        assertThat(ReconCategory.of("MISMATCH", -5L)).isEqualTo(ReconCategory.EXCESS);
        assertThat(ReconCategory.of("MISMATCH", null)).isEqualTo(ReconCategory.REVIEW);
        assertThat(ReconCategory.of("RESET", 0L)).isEqualTo(ReconCategory.REVIEW);
        assertThat(ReconCategory.of(null, 10L)).isEqualTo(ReconCategory.REVIEW);
    }

    @Test
    void brokenReconciliationIsQuarantinedNotRejected() {
        var out = service.reconciliation(key, "ST01", "{\"status\":".getBytes(StandardCharsets.UTF_8));
        assertThat(out.result()).isEqualTo(IngestResult.QUARANTINED);
        assertThat(quarantined).containsExactly("reconciliation: invalid JSON");   // tiền tố -> đếm RECON_QUARANTINE
    }

    @Test
    void reconciliationWithMissingFieldsIsStillKept() {
        var out = service.reconciliation(key, "ST01", "{\"diffMl\":\"abc\",\"to\":\"not a time\",\"forced\":\"yes\"}".getBytes(StandardCharsets.UTF_8));
        assertThat(out.result()).isEqualTo(IngestResult.STORED);
        assertThat(out.deviceTxId()).startsWith("ST01-H");
        assertThat(out.notes()).contains("status missing/invalid -> UNKNOWN", "reconId missing/too long -> content hash");
        var r = only();
        assertThat(r.status()).isEqualTo("UNKNOWN");
        assertThat(r.category()).isEqualTo(ReconCategory.REVIEW);
        assertThat(r.diffMl()).isNull();
        assertThat(r.windowTo()).isNull();
        assertThat(r.forced()).isNull();
    }

    @Test
    void reconciliationNeedsValidKey() {
        assertThatThrownBy(() -> service.reconciliation("wrong", "ST01", RECON.getBytes(StandardCharsets.UTF_8)))
            .isInstanceOf(DeviceAuthenticationException.class);
        assertThat(recons).isEmpty();
    }

    @Test
    void resolveRecordsWhoAndNoteOr404() {
        service.resolveReconciliation("ST01", 1, "admin", "  da kiem tra: tru 1 bom thu  ");
        assertThat(resolvedRecon).containsExactly("ST01|1|admin|da kiem tra: tru 1 bom thu");
        assertThatThrownBy(() -> service.resolveReconciliation("ST01", 99, "admin", null))
            .isInstanceOf(RecordNotFoundException.class);
        assertThatThrownBy(() -> service.resolveQuarantine("ST01", 5, "admin", null))
            .isInstanceOf(RecordNotFoundException.class);
    }
}
