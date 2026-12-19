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
