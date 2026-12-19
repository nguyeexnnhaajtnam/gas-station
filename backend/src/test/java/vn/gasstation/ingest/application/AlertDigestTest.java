package vn.gasstation.ingest.application;

import org.junit.jupiter.api.Test;

import java.time.Duration;
import java.time.Instant;
import java.util.List;
import java.util.Set;

import static org.assertj.core.api.Assertions.assertThat;

class AlertDigestTest {
    private static final Instant T0 = Instant.parse("2026-12-06T01:00:00Z");
    private final AlertDigest digest = new AlertDigest(
        Set.of("OFFLINE", "DEVICE_BADQ", "RECON_MISSING", "LAST_HTTP"), Duration.ofHours(6));

    private static AlertDigest.Entry e(String code, String... alerts) { return new AlertDigest.Entry(code, List.of(alerts)); }

    private String send(Instant at, AlertDigest.Entry... entries) {
        var msg = digest.evaluate(at, List.of(entries));
        msg.ifPresent(m -> digest.confirmSent());
        return msg.orElse(null);
    }

    @Test
    void newAlertIsSentOnceThenSilentUntilReminder() {
        String first = send(T0, e("ST01", "OFFLINE"), e("ST02"));
        assertThat(first).contains("ST01").contains("mất liên lạc").contains("(mới)").doesNotContain("ST02");
        assertThat(send(T0.plus(Duration.ofMinutes(15)), e("ST01", "OFFLINE"))).isNull();
        assertThat(send(T0.plus(Duration.ofHours(5)), e("ST01", "OFFLINE"))).isNull();
        assertThat(send(T0.plus(Duration.ofHours(6)), e("ST01", "OFFLINE"))).contains("vẫn còn");
        assertThat(send(T0.plus(Duration.ofHours(7)), e("ST01", "OFFLINE"))).isNull();
    }

    @Test
    void countIncreaseIsNewsDecreaseIsNot() {
        send(T0, e("ST01", "RECON_MISSING:1"));
        assertThat(send(T0.plusSeconds(900), e("ST01", "RECON_MISSING:2"))).contains("tăng từ 1");
        assertThat(send(T0.plusSeconds(1800), e("ST01", "RECON_MISSING:1"))).isNull();          // đã xử lý 1 cái
        assertThat(send(T0.plusSeconds(2700), e("ST01", "RECON_MISSING:2"))).contains("tăng từ 1");  // lại có cái mới
    }

    @Test
    void recoveryIsReportedOnce() {
        send(T0, e("ST01", "DEVICE_BADQ:3"));
        assertThat(send(T0.plusSeconds(900), e("ST01"))).contains("ST01").contains("hết cảnh báo");
        assertThat(send(T0.plusSeconds(1800), e("ST01"))).isNull();
    }

    @Test
    void ignoredTypesNeverTriggerNorCountAsRecovery() {
        assertThat(send(T0, e("ST01", "NO_STATION_REF", "NEVER_SEEN"))).isNull();
        send(T0, e("ST02", "OFFLINE", "NO_STATION_REF"));
        assertThat(send(T0.plusSeconds(900), e("ST02", "NO_STATION_REF"))).contains("hết cảnh báo");
    }

    @Test
    void oneDigestForManyStationsWithUnchangedAlertsListed() {
        send(T0, e("ST01", "OFFLINE"));
        String msg = send(T0.plusSeconds(900), e("ST01", "OFFLINE", "DEVICE_BADQ:2"), e("ST02", "RECON_MISSING:1"));
        assertThat(msg.lines().filter(l -> l.startsWith("⚠️")).count()).isEqualTo(2);
        assertThat(msg).contains("còn: mất liên lạc");
    }

    @Test
    void failedSendIsRetriedNextCycle() {
        assertThat(digest.evaluate(T0, List.of(e("ST01", "OFFLINE")))).isPresent();   // không confirmSent = gửi lỗi
        assertThat(send(T0.plusSeconds(900), e("ST01", "OFFLINE"))).contains("(mới)");
        assertThat(send(T0.plusSeconds(1800), e("ST01", "OFFLINE"))).isNull();
    }

    @Test
    void lastHttpCodeChangeIsNews() {
        send(T0, e("ST01", "LAST_HTTP:301"));
        assertThat(send(T0.plusSeconds(900), e("ST01", "LAST_HTTP:301"))).isNull();
        assertThat(send(T0.plusSeconds(1800), e("ST01", "LAST_HTTP:500"))).contains("HTTP 500").contains("trước: 301");
        assertThat(send(T0.plusSeconds(2700), e("ST01", "LAST_HTTP:404"))).contains("HTTP 404");
    }

    @Test
    void removedDeviceIsForgottenSilently() {
        send(T0, e("ST01", "OFFLINE"));
        assertThat(send(T0.plusSeconds(900))).isNull();
        assertThat(send(T0.plusSeconds(1800), e("ST01", "OFFLINE"))).contains("(mới)");
    }

    @Test
    void emptyTypeSetMeansAllTypes() {
        var all = new AlertDigest(Set.of(), Duration.ofHours(6));
        assertThat(all.evaluate(T0, List.of(e("ST01", "NO_STATION_REF")))).hasValueSatisfying(m -> assertThat(m).contains("NO_STATION_REF"));
    }
}
