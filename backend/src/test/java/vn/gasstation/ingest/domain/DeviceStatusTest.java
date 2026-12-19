package vn.gasstation.ingest.domain;

import org.junit.jupiter.api.Test;

import java.time.Instant;
import java.time.OffsetDateTime;
import java.time.ZoneOffset;

import static org.assertj.core.api.Assertions.assertThat;

class DeviceStatusTest {
    private static final Instant NOW = Instant.parse("2026-12-04T13:00:00Z");
    private static OffsetDateTime ago(long minutes) { return NOW.minusSeconds(minutes * 60).atOffset(ZoneOffset.UTC); }

    @Test
    void healthyDeviceHasNoAlerts() {
        assertThat(new DeviceStatus("ST01", "uuid", "acct", true, true, ago(2), ago(2), "0.2.0", 0, 0, 0, 0, 0, 0, 0).alerts(NOW)).isEmpty();
    }

    @Test
    void reportsEveryProblem() {
        assertThat(new DeviceStatus("ST01", null, null, false, true, ago(30), ago(30), "0.2.0", 150, 2, 1, 0, 0, 0, 0).alerts(NOW))
            .containsExactly("DEVICE_BADQ:2", "SERVER_QUARANTINE:1", "NO_STATION_REF", "BACKLOG:150", "OFFLINE");
        assertThat(new DeviceStatus("ST01", "uuid", "acct", true, true, null, null, null, null, null, 0, 0, 0, 0, 0).alerts(NOW)).containsExactly("NEVER_SEEN");
    }

    @Test
    void forcedBindingStaysFlaggedUntilVerified() {
        assertThat(new DeviceStatus("ST01", "uuid", "acct", false, true, ago(2), ago(2), "0.2.0", 0, 0, 0, 0, 0, 0, 0).alerts(NOW))
            .containsExactly("STATION_REF_UNVERIFIED");
    }

    @Test
    void disabledDeviceIsSilent() {
        assertThat(new DeviceStatus("ST01", null, null, false, false, null, null, null, null, 5, 5, 0, 0, 0, 0).alerts(NOW)).isEmpty();
    }

    @Test
    void reconciliationAlertsKeepDirection() {
        assertThat(new DeviceStatus("ST01", "uuid", "acct", true, true, ago(2), ago(2), "0.4.0", 0, 0, 0, 1, 2, 3, 4).alerts(NOW))
            .containsExactly("RECON_MISSING:2", "RECON_EXCESS:3", "RECON_REVIEW:4", "RECON_QUARANTINE:1");
        assertThat(new DeviceStatus("ST01", "uuid", "acct", true, true, ago(2), ago(2), "0.4.0", 0, 0, 0, 0, 0, 1, 0).alerts(NOW))
            .containsExactly("RECON_EXCESS:1");   // dư KHÔNG bị báo thành thiếu
    }

    @Test
    void lastHttpErrorAlertsButNetworkBlipDoesNot() {
        assertThat(new DeviceStatus("ST01", "uuid", "acct", true, true, ago(2), ago(2), "0.5.0", 0, 0, 0, 0, 0, 0, 0, 301).alerts(NOW))
            .containsExactly("LAST_HTTP:301");
        assertThat(new DeviceStatus("ST01", "uuid", "acct", true, true, ago(2), ago(2), "0.5.0", 0, 0, 0, 0, 0, 0, 0, 0).alerts(NOW)).isEmpty();
        assertThat(new DeviceStatus("ST01", "uuid", "acct", true, true, ago(2), ago(2), "0.5.0", 0, 0, 0, 0, 0, 0, 0, 200).alerts(NOW)).isEmpty();
        assertThat(new DeviceStatus("ST01", "uuid", "acct", true, true, ago(2), ago(2), "0.5.0", 0, 0, 0, 0, 0, 0, 0, -1).alerts(NOW)).isEmpty();
    }

    @Test
    void parseLastHttpFromHeartbeat() {
        assertThat(DeviceStatus.parseLastHttp("{\"fw\":\"0.5.0\",\"rtcOk\":true,\"lastHttp\":503}")).isEqualTo(503);
        assertThat(DeviceStatus.parseLastHttp("{\"lastHttp\" : -1}")).isEqualTo(-1);
        assertThat(DeviceStatus.parseLastHttp("{broken")).isNull();
        assertThat(DeviceStatus.parseLastHttp(null)).isNull();
    }
}
