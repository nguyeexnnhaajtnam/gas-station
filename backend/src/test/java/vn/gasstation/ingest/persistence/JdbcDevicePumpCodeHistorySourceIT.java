package vn.gasstation.ingest.persistence;

import org.flywaydb.core.Flyway;
import org.junit.jupiter.api.AfterAll;
import org.junit.jupiter.api.BeforeAll;
import org.junit.jupiter.api.Test;
import org.junit.jupiter.api.condition.EnabledIfEnvironmentVariable;
import org.springframework.jdbc.core.simple.JdbcClient;
import org.springframework.jdbc.datasource.DriverManagerDataSource;
import vn.gasstation.ingest.domain.StationBinding;
import vn.gasstation.pumpcode.application.PumpCodeHistorySearchRequest;
import vn.gasstation.pumpcode.domain.HistorySource;
import vn.gasstation.pumpcode.domain.PumpCodeHistory;

import java.time.LocalDate;

import static org.assertj.core.api.Assertions.assertThat;

/**
 * Chạy SQL thật trên Postgres trong một schema riêng (tạo + Flyway V1..Vn + xoá).
 * Bật bằng: GAS_IT_DB_URL=jdbc:postgresql://localhost:5432/gas-dev GAS_IT_DB_USER=.. GAS_IT_DB_PASSWORD=.. mvn test -Dtest=*IT
 */
@EnabledIfEnvironmentVariable(named = "GAS_IT_DB_URL", matches = ".+")
class JdbcDevicePumpCodeHistorySourceIT {
    private static final String SCHEMA = "it_device_history";
    private static final String STATION = "11111111-2222-3333-4444-555555555555";
    private static final LocalDate DAY = LocalDate.of(2026, 12, 4);
    private static DriverManagerDataSource ds;
    private static JdbcClient jdbc;
    private static JdbcDevicePumpCodeHistorySource source;

    @BeforeAll
    static void setUp() {
        ds = new DriverManagerDataSource(System.getenv("GAS_IT_DB_URL"), System.getenv("GAS_IT_DB_USER"),
            System.getenv("GAS_IT_DB_PASSWORD"));
        JdbcClient.create(ds).sql("DROP SCHEMA IF EXISTS " + SCHEMA + " CASCADE").update();
        Flyway.configure().dataSource(ds).schemas(SCHEMA).createSchemas(true).load().migrate();
        var scoped = new DriverManagerDataSource(System.getenv("GAS_IT_DB_URL") + (System.getenv("GAS_IT_DB_URL").contains("?") ? "&" : "?")
            + "currentSchema=" + SCHEMA, System.getenv("GAS_IT_DB_USER"), System.getenv("GAS_IT_DB_PASSWORD"));
        jdbc = JdbcClient.create(scoped);
        source = new JdbcDevicePumpCodeHistorySource(jdbc);
        var creds = new JdbcDeviceCredentialStore(jdbc);

        jdbc.sql("INSERT INTO device_credential(station_code, api_key_hash) VALUES ('ST01', repeat('a',64)), ('ST02', repeat('b',64)), ('ST03', repeat('c',64))").update();
        assertThat(creds.bindStation(new StationBinding("ST01", STATION, "toanstore", "CH Toan", true))).isTrue();
        assertThat(creds.bindStation(new StationBinding("ST02", "other-station", null, null, false))).isTrue();
        // ST03 chưa gắn trạm
        insert("ST01-01-1", "ST01", "01", "RON 95-III", 120000, 5.581, "'2026-12-04 20:30:00+07'", "'2026-12-04 20:31:00+07'");
        insert("ST01-02-2", "ST01", "02", "DO 0,05S-II", 50000, 2.5, "'2026-12-04 08:00:00+07'", "'2026-12-04 08:00:05+07'");
        // RTC chưa đặt giờ (năm 2000) -> phải dùng received_at, vẫn thuộc ngày 4/12
        insert("ST01-01-3", "ST01", "01", "RON 95-III", 20000, 1, "'2000-01-01 00:01:00+07'", "'2026-12-04 12:00:00+07'");
        // Không có finished_at
        insert("ST01-01-4", "ST01", "01", "RON 95-III", 10000, 0.5, "NULL", "'2026-12-04 13:00:00+07'");
        // Ngày khác
        insert("ST01-01-5", "ST01", "01", "RON 95-III", 99999, 4, "'2026-12-03 23:59:00+07'", "'2026-12-03 23:59:30+07'");
        // 00:30 giờ VN ngày 5/12 = 17:30 UTC ngày 4/12 -> KHÔNG thuộc ngày 4/12 theo giờ VN
        insert("ST01-01-6", "ST01", "01", "RON 95-III", 30000, 1.5, "'2026-12-04 17:30:00+00'", "'2026-12-04 17:30:10+00'");
        insert("ST02-01-1", "ST02", "01", "RON 95-III", 777, 1, "'2026-12-04 10:00:00+07'", "'2026-12-04 10:00:00+07'");
        insert("ST03-01-1", "ST03", "01", "RON 95-III", 888, 1, "'2026-12-04 10:00:00+07'", "'2026-12-04 10:00:00+07'");
    }

    private static void insert(String txId, String station, String disp, String fuel, long amount, double volume,
                               String finished, String received) {
        jdbc.sql("INSERT INTO device_transaction(device_tx_id, station_code, dispenser, pump_code, fuel_type, unit_price, "
            + "volume, amount, finished_at, received_at) VALUES (?, ?, ?, ?, ?, 21500, ?, ?, " + finished + ", " + received + ")")
            .params(txId, station, disp, txId.substring(txId.lastIndexOf('-') + 1), fuel, volume, amount).update();
    }

    @AfterAll
    static void tearDown() {
        JdbcClient.create(ds).sql("DROP SCHEMA IF EXISTS " + SCHEMA + " CASCADE").update();
    }

    private static PumpCodeHistorySearchRequest req(String pump, String fuel, String customer, String amount,
                                                    String status, String sort) {
        return new PumpCodeHistorySearchRequest(DAY, DAY, pump, fuel, customer, amount, null, status, sort, 0, 50);
    }

    private static PumpCodeHistorySearchRequest day() { return req(null, null, null, null, null, null); }

    @Test
    void onlyBoundStationAndVietnamDay() {
        var rows = source.find(STATION, day(), 0, 50);
        assertThat(rows).extracting(PumpCodeHistory::pumpCode).containsExactly("1", "4", "3", "2");   // mới -> cũ
        assertThat(source.count(STATION, day())).isEqualTo(4);
        assertThat(rows).allMatch(r -> r.source() == HistorySource.DEVICE);
        assertThat(source.count("not-bound", day())).isZero();
    }

    @Test
    void implausibleOrMissingDeviceTimeFallsBackToReceivedAt() {
        var rows = source.find(STATION, day(), 0, 50);
        assertThat(rows.stream().filter(r -> r.pumpCode().equals("3")).findFirst().orElseThrow().finishedAt().toString())
            .isEqualTo("2026-12-04T12:00+07:00");
        assertThat(rows.stream().filter(r -> r.pumpCode().equals("4")).findFirst().orElseThrow().finishedAt().toString())
            .isEqualTo("2026-12-04T13:00+07:00");
    }

    @Test
    void ordersAndPages() {
        assertThat(source.find(STATION, req(null, null, null, null, null, "finishedAt,asc"), 0, 2))
            .extracting(PumpCodeHistory::pumpCode).containsExactly("2", "3");
        assertThat(source.find(STATION, req(null, null, null, null, null, "amount,desc"), 0, 50))
            .extracting(PumpCodeHistory::pumpCode).containsExactly("1", "2", "3", "4");
        assertThat(source.find(STATION, day(), 2, 2)).extracting(PumpCodeHistory::pumpCode).containsExactly("3", "2");
    }

    @Test
    void appliesScreenFilters() {
        assertThat(source.count(STATION, req("2", null, null, null, null, null))).as("pump '2' == dispenser '02'").isEqualTo(1);
        assertThat(source.count(STATION, req(null, "do 0,05s-ii", null, null, null, null))).isEqualTo(1);
        assertThat(source.count(STATION, req(null, null, null, ">=50000", null, null))).isEqualTo(2);
        assertThat(source.count(STATION, req(null, null, null, "20000", null, null))).isEqualTo(1);
        assertThat(source.count(STATION, req(null, null, null, "khoang 1-2tr", null, null))).as("unsupported syntax").isZero();
        assertThat(source.count(STATION, req(null, null, "Cty ABC", null, null, null))).as("device has no customer").isZero();
        assertThat(source.count(STATION, req(null, null, null, null, "ISSUED", null))).as("device never issued").isZero();
        assertThat(source.count(STATION, req(null, null, null, null, "NOT_ISSUED", null))).isEqualTo(4);
    }

    @Test
    void statusesExposeBindingAndUnboundAlert() {
        var statuses = new JdbcDeviceCredentialStore(jdbc).statuses();
        assertThat(statuses).filteredOn(s -> s.stationCode().equals("ST01")).singleElement()
            .satisfies(s -> {
                assertThat(s.stationRef()).isEqualTo(STATION);
                assertThat(s.stationRefCode()).isEqualTo("toanstore");
            });
        assertThat(statuses).filteredOn(s -> s.stationCode().equals("ST03")).singleElement()
            .satisfies(s -> assertThat(s.alerts(java.time.Instant.now())).contains("NO_STATION_REF"));
    }

    @Test
    void keyRotationKeepsBinding() {
        var creds = new JdbcDeviceCredentialStore(jdbc);
        creds.save(new vn.gasstation.ingest.domain.DeviceCredential("ST01", "f".repeat(64), null, true));
        assertThat(creds.statuses()).filteredOn(s -> s.stationCode().equals("ST01")).singleElement()
            .satisfies(s -> assertThat(s.stationRef()).isEqualTo(STATION));
    }
}
