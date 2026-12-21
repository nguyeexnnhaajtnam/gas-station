package vn.gasstation.ingest.application;

import com.fasterxml.jackson.databind.DeserializationFeature;
import com.fasterxml.jackson.databind.ObjectMapper;
import org.junit.jupiter.api.Test;
import vn.gasstation.ingest.application.DeviceTransactionNormalizer.Accepted;
import vn.gasstation.ingest.application.DeviceTransactionNormalizer.Rejected;

import java.time.Instant;

import static org.assertj.core.api.Assertions.assertThat;

class DeviceTransactionNormalizerTest {
    private static final Instant NOW = Instant.parse("2026-12-04T13:00:00Z");
    private final ObjectMapper mapper = new ObjectMapper().enable(DeserializationFeature.USE_BIG_DECIMAL_FOR_FLOATS);
    private final DeviceTransactionNormalizer normalizer = new DeviceTransactionNormalizer();

    private DeviceTransactionNormalizer.Result run(String json) throws Exception {
        return normalizer.normalize("ST01", mapper.readTree(json), NOW);
    }

    private Accepted accepted(String json) throws Exception {
        var r = run(json);
        assertThat(r).isInstanceOf(Accepted.class);
        return (Accepted) r;
    }

    @Test
    void cleanFirmwarePayloadPassesUntouched() throws Exception {
        var a = accepted("""
            {"stationId":"ST01","dispenser":"01","pumpCode":"412695347","deviceTxId":"ST01-01-412695347",
             "fuelType":"RON 95-III","unitPrice":21500,"volume":5.581,"amount":120000,"finishedAt":"2026-12-04T20:30:00+07:00"}""");
        assertThat(a.notes()).isEmpty();
        assertThat(a.transaction().volume()).isEqualByComparingTo("5.581");
        assertThat(a.transaction().finishedAt().toString()).isEqualTo("2026-12-04T20:30+07:00");
    }

    @Test
    void roundsExcessPrecision() throws Exception {
        var a = accepted("{\"pumpCode\":\"1\",\"dispenser\":\"01\",\"unitPrice\":21500.005,\"volume\":5.5815,\"amount\":120000.004}");
        assertThat(a.transaction().volume()).isEqualByComparingTo("5.582");
        assertThat(a.transaction().amount()).isEqualByComparingTo("120000.00");
        assertThat(a.transaction().unitPrice()).isEqualByComparingTo("21500.01");
        assertThat(a.notes()).anyMatch(n -> n.startsWith("volume rounded"));
    }

    @Test
    void trailingZerosAreNotAChange() throws Exception {
        assertThat(accepted("{\"deviceTxId\":\"ST01-01-1\",\"pumpCode\":\"1\",\"dispenser\":\"01\",\"unitPrice\":1,\"volume\":5.5810,\"amount\":1}")
            .notes()).isEmpty();
    }

    @Test
    void acceptsNumbersAsStringsAndCommaDecimal() throws Exception {
        var a = accepted("{\"pumpCode\":\"1\",\"dispenser\":\"01\",\"unitPrice\":\"21500\",\"volume\":\"5,581\",\"amount\":\" 120000 \"}");
        assertThat(a.transaction().volume()).isEqualByComparingTo("5.581");
        assertThat(a.transaction().amount()).isEqualByComparingTo("120000");
    }

    @Test
    void derivesMissingPriceOrVolume() throws Exception {
        assertThat(accepted("{\"pumpCode\":\"1\",\"dispenser\":\"01\",\"volume\":5,\"amount\":100000}").transaction().unitPrice())
            .isEqualByComparingTo("20000");
        assertThat(accepted("{\"pumpCode\":\"1\",\"dispenser\":\"01\",\"unitPrice\":20000,\"amount\":100000}").transaction().volume())
            .isEqualByComparingTo("5");
        assertThat(accepted("{\"pumpCode\":\"1\",\"dispenser\":\"01\",\"volume\":0,\"amount\":0}").transaction().unitPrice())
            .isEqualByComparingTo("0");
    }

    @Test
    void repairsIdentity() throws Exception {
        var a = accepted("{\"pumpCode\":\"77\",\"dispenser\":\"3\",\"volume\":1,\"amount\":1}");
        assertThat(a.transaction().dispenser()).isEqualTo("03");
        assertThat(a.transaction().deviceTxId()).isEqualTo("ST01-03-77");

        assertThat(accepted("{\"deviceTxId\":\"01-99\",\"volume\":1,\"amount\":1}").transaction())
            .satisfies(t -> {
                assertThat(t.deviceTxId()).isEqualTo("ST01-01-99");
                assertThat(t.pumpCode()).isEqualTo("99");
                assertThat(t.dispenser()).isEqualTo("00");
            });

        String longId = "ST01-" + "x".repeat(80);
        var h1 = accepted("{\"deviceTxId\":\"" + longId + "\",\"pumpCode\":\"1\",\"volume\":1,\"amount\":1}").transaction().deviceTxId();
        var h2 = accepted("{\"deviceTxId\":\"" + longId + "\",\"pumpCode\":\"1\",\"volume\":1,\"amount\":1}").transaction().deviceTxId();
        assertThat(h1).hasSize(64).startsWith("ST01-h").isEqualTo(h2);   // tất định -> vẫn chống trùng
    }

    @Test
    void cleansAndTruncatesText() throws Exception {
        var a = accepted("{\"pumpCode\":\"1\",\"dispenser\":\"01\",\"volume\":1,\"amount\":1,\"fuelType\":\"RON\\u0000 95\\n" + "Y".repeat(80) + "\"}");
        assertThat(a.transaction().fuelType()).hasSize(64).startsWith("RON 95YYY");
    }

    @Test
    void handlesBadTimes() throws Exception {
        assertThat(accepted("{\"pumpCode\":\"1\",\"dispenser\":\"01\",\"volume\":1,\"amount\":1,\"finishedAt\":\"2026-12-04T20:30:00\"}")
            .transaction().finishedAt().getOffset().getTotalSeconds()).isEqualTo(7 * 3600);
        var garbage = accepted("{\"pumpCode\":\"1\",\"dispenser\":\"01\",\"volume\":1,\"amount\":1,\"finishedAt\":\"45/13/26\"}");
        assertThat(garbage.transaction().finishedAt()).isNull();
        assertThat(garbage.notes()).anyMatch(n -> n.contains("finishedAt unparseable"));
        var oldClock = accepted("{\"pumpCode\":\"1\",\"dispenser\":\"01\",\"volume\":1,\"amount\":1,\"finishedAt\":\"2000-01-01T00:05:00+07:00\"}");
        assertThat(oldClock.transaction().finishedAt()).isNotNull();
        assertThat(oldClock.notes()).anyMatch(n -> n.contains("implausible"));
    }

    // ---------- Giao dịch BÙ (firmware 0.7.0+, CLAUDE.md §14 mục 12/14.13) ----------
    @Test
    void gapFillTransactionKeepsReasonAndMetadata() throws Exception {
        var a = accepted("""
            {"pumpCode":"1","dispenser":"01","unitPrice":50000,"volume":16.705,"amount":835250,
             "gapFill":true,"gapReason":"immediate","gapMeta":{"lastActiveAmount":835000,"lastActiveVolume":16.70}}""");
        var tx = a.transaction();
        assertThat(tx.gapFill()).isTrue();
        assertThat(tx.gapReason()).isEqualTo("immediate");
        assertThat(tx.gapMetaAmount()).isEqualByComparingTo("835000");
        assertThat(tx.gapMetaVolume()).isEqualByComparingTo("16.70");
        // Vẫn là 1 giao dịch bình thường về mặt nhận dạng/chống trùng — không có field riêng nào khác đi.
        assertThat(tx.amount()).isEqualByComparingTo("835250");
    }

    @Test
    void gapFillWithoutMetaIsStillAccepted() throws Exception {   // phát hiện lúc boot, chưa từng thấy "đang bơm"
        var a = accepted("""
            {"pumpCode":"9","dispenser":"01","unitPrice":50000,"volume":10,"amount":500000,
             "gapFill":true,"gapReason":"boot"}""");
        var tx = a.transaction();
        assertThat(tx.gapFill()).isTrue();
        assertThat(tx.gapReason()).isEqualTo("boot");
        assertThat(tx.gapMetaAmount()).isNull();
        assertThat(tx.gapMetaVolume()).isNull();
    }

    @Test
    void normalTransactionDefaultsGapFillToFalse() throws Exception {
        var a = accepted("{\"pumpCode\":\"1\",\"dispenser\":\"01\",\"unitPrice\":20000,\"volume\":1,\"amount\":20000}");
        assertThat(a.transaction().gapFill()).isFalse();
        assertThat(a.transaction().gapReason()).isNull();
    }

    @Test
    void gapReasonIsTruncatedAndMetaIgnoredWhenGapFillFalse() throws Exception {
        // gapFill không phải true (hoặc thiếu) -> bỏ qua gapReason/gapMeta dù client có gửi kèm (payload sai quy ước).
        var a = accepted("""
            {"pumpCode":"1","dispenser":"01","unitPrice":1,"volume":1,"amount":1,
             "gapReason":"should-be-ignored","gapMeta":{"lastActiveAmount":1,"lastActiveVolume":1}}""");
        assertThat(a.transaction().gapFill()).isFalse();
        assertThat(a.transaction().gapReason()).isNull();
        assertThat(a.transaction().gapMetaAmount()).isNull();

        var long_ = accepted("{\"pumpCode\":\"2\",\"dispenser\":\"01\",\"unitPrice\":1,\"volume\":1,\"amount\":1,"
            + "\"gapFill\":true,\"gapReason\":\"" + "x".repeat(40) + "\"}");
        assertThat(long_.transaction().gapReason()).hasSize(DeviceTransactionNormalizer.GAP_REASON_MAX);
        assertThat(long_.notes()).anyMatch(n -> n.contains("gapReason truncated"));
    }

    @Test
    void rejectsOnlyWhatCannotBeASale() throws Exception {
        assertThat(run("[]")).isInstanceOf(Rejected.class);
        assertThat(run("{\"pumpCode\":\"1\",\"volume\":1}")).isInstanceOf(Rejected.class);
        assertThat(run("{\"pumpCode\":\"1\",\"volume\":1,\"amount\":\"abc\"}")).isInstanceOf(Rejected.class);
        assertThat(run("{\"pumpCode\":\"1\",\"volume\":1,\"amount\":-5}")).isInstanceOf(Rejected.class);
        assertThat(run("{\"volume\":1,\"amount\":1}")).isInstanceOf(Rejected.class);
        assertThat(run("{\"pumpCode\":\"1\",\"amount\":1}")).isInstanceOf(Rejected.class);
        assertThat(run("{\"pumpCode\":\"1\",\"volume\":1,\"amount\":1e15}")).isInstanceOf(Rejected.class);
    }
}
