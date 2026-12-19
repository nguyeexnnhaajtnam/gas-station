package vn.gasstation.ingest.persistence;

import org.flywaydb.core.Flyway;
import org.junit.jupiter.api.AfterAll;
import org.junit.jupiter.api.BeforeAll;
import org.junit.jupiter.api.Test;
import org.junit.jupiter.api.condition.EnabledIfEnvironmentVariable;
import org.springframework.jdbc.core.simple.JdbcClient;
import org.springframework.jdbc.datasource.DriverManagerDataSource;
import vn.gasstation.ingest.domain.DeviceReconciliation;
import vn.gasstation.ingest.domain.DeviceStatus;
import vn.gasstation.ingest.domain.ReconCategory;

import java.nio.charset.StandardCharsets;
import java.time.Instant;
import java.time.OffsetDateTime;

import static org.assertj.core.api.Assertions.assertThat;

/**
 * SQL đối soát + cảnh báo trên Postgres thật, schema riêng (Flyway V1..Vn, tạo rồi xoá).
 * Bật bằng: GAS_IT_DB_URL=... GAS_IT_DB_USER=... GAS_IT_DB_PASSWORD=... mvn test -Dtest=*IT
 */
@EnabledIfEnvironmentVariable(named = "GAS_IT_DB_URL", matches = ".+")
class JdbcDeviceReconciliationStoreIT {
    private static final String SCHEMA = "it_device_recon";
    private static DriverManagerDataSource ds;
    private static JdbcClient jdbc;
    private static JdbcDeviceReconciliationStore store;
    private static JdbcDeviceCredentialStore creds;
    private static JdbcIngestQuarantineStore quarantine;

    @BeforeAll
    static void setUp() {
        String url = System.getenv("GAS_IT_DB_URL");
        ds = new DriverManagerDataSource(url, System.getenv("GAS_IT_DB_USER"), System.getenv("GAS_IT_DB_PASSWORD"));
        JdbcClient.create(ds).sql("DROP SCHEMA IF EXISTS " + SCHEMA + " CASCADE").update();
        Flyway.configure().dataSource(ds).schemas(SCHEMA).createSchemas(true).load().migrate();
        jdbc = JdbcClient.create(new DriverManagerDataSource(url + (url.contains("?") ? "&" : "?") + "currentSchema=" + SCHEMA,
            System.getenv("GAS_IT_DB_USER"), System.getenv("GAS_IT_DB_PASSWORD")));
        store = new JdbcDeviceReconciliationStore(jdbc);
        creds = new JdbcDeviceCredentialStore(jdbc);
        quarantine = new JdbcIngestQuarantineStore(jdbc);
        jdbc.sql("INSERT INTO device_credential(station_code, api_key_hash) VALUES ('ST01', repeat('a',64)), ('ST02', repeat('b',64))").update();
    }

    @AfterAll
    static void tearDown() {
        JdbcClient.create(ds).sql("DROP SCHEMA IF EXISTS " + SCHEMA + " CASCADE").update();
    }

    private static DeviceReconciliation rec(String station, long window, String status, long diff) {
        return new DeviceReconciliation(0, station, station + "-01-W" + window, "01", status, ReconCategory.of(status, diff),
            window, false, false, 14030L, 14030L - diff, diff, 2, null, 12345678L, 12347081L, 2,
            OffsetDateTime.parse("2026-12-04T20:00:00+07:00"), OffsetDateTime.parse("2026-12-04T20:15:00+07:00"),
            null, false, null, null, null);
    }

    private static DeviceStatus status(String station) {
        return creds.statuses().stream().filter(s -> s.stationCode().equals(station)).findFirst().orElseThrow();
    }

    @Test
    void directionCountsDedupAndResolve() {
        assertThat(store.insertIfAbsent(rec("ST01", 7, "MISSING", 1999), "{}")).isTrue();
        assertThat(store.insertIfAbsent(rec("ST01", 7, "MISSING", 1999), "{}")).isFalse();    // gửi lại
        assertThat(store.insertIfAbsent(rec("ST01", 8, "MISSING", 1999), "{}")).isTrue();     // cùng số, cửa sổ khác
        assertThat(store.insertIfAbsent(rec("ST01", 9, "EXCESS", -5000), "{}")).isTrue();
        assertThat(store.insertIfAbsent(rec("ST01", 10, "RESET", 0), "{}")).isTrue();
        assertThat(store.insertIfAbsent(rec("ST01", 11, "OK", 0), "{}")).isTrue();           // snapshot khớp
        assertThat(store.insertIfAbsent(rec("ST02", 7, "MISSING", 1999), "{}")).isTrue();     // trạm khác, cùng reconId đuôi
        quarantine.save("ST01", "reconciliation: invalid JSON", "{\"status\":".getBytes(StandardCharsets.UTF_8));

        var s = status("ST01");
        assertThat(s.reconMissing()).isEqualTo(2);
        assertThat(s.reconExcess()).isEqualTo(1);
        assertThat(s.reconReview()).isEqualTo(1);
        assertThat(s.reconQuarantineCount()).isEqualTo(1);
        assertThat(s.alerts(Instant.now())).contains("RECON_MISSING:2", "RECON_EXCESS:1", "RECON_REVIEW:1",
            "RECON_QUARANTINE:1", "SERVER_QUARANTINE:1");

        var list = store.list("ST01", 50);
        assertThat(list).hasSize(5);
        assertThat(list.get(0).category()).isEqualTo(ReconCategory.OK);           // mới nhất trước
        var excess = list.stream().filter(r -> r.category() == ReconCategory.EXCESS).findFirst().orElseThrow();
        assertThat(excess.diffMl()).isEqualTo(-5000L);
        assertThat(excess.windowIndex()).isEqualTo(9L);

        long missingId = list.stream().filter(r -> r.reconId().equals("ST01-01-W7")).findFirst().orElseThrow().id();
        assertThat(store.resolve("ST02", missingId, "admin", "x")).isFalse();     // không thuộc thiết bị này
        assertThat(store.resolve("ST01", missingId, "admin", "da kiem tra")).isTrue();
        assertThat(status("ST01").reconMissing()).isEqualTo(1);
        var resolved = store.list("ST01", 50).stream().filter(r -> r.id() == missingId).findFirst().orElseThrow();
        assertThat(resolved.resolved()).isTrue();
        assertThat(resolved.resolvedBy()).isEqualTo("admin");
        assertThat(resolved.resolvedNote()).isEqualTo("da kiem tra");
        assertThat(resolved.resolvedAt()).isNotNull();

        long qid = quarantine.list("ST01", 10).get(0).id();
        assertThat(quarantine.resolve("ST01", qid, "admin", null)).isTrue();
        assertThat(status("ST01").reconQuarantineCount()).isZero();
        assertThat(status("ST01").serverQuarantineCount()).isZero();
    }
}
