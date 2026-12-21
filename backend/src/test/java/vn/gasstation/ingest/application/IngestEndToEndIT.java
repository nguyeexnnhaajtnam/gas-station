package vn.gasstation.ingest.application;

import org.flywaydb.core.Flyway;
import org.junit.jupiter.api.AfterAll;
import org.junit.jupiter.api.BeforeAll;
import org.junit.jupiter.api.Test;
import org.junit.jupiter.api.condition.EnabledIfEnvironmentVariable;
import org.springframework.beans.factory.ObjectProvider;
import org.springframework.http.MediaType;
import org.springframework.jdbc.core.simple.JdbcClient;
import org.springframework.jdbc.datasource.DriverManagerDataSource;
import org.springframework.test.web.servlet.MockMvc;
import org.springframework.test.web.servlet.setup.MockMvcBuilders;
import vn.gasstation.ingest.api.IngestController;
import vn.gasstation.ingest.api.IngestExceptionHandler;
import vn.gasstation.ingest.api.IngestRawBodyFilter;
import vn.gasstation.ingest.persistence.JdbcDeviceCredentialStore;
import vn.gasstation.ingest.persistence.JdbcDeviceReconciliationStore;
import vn.gasstation.ingest.persistence.JdbcDeviceTransactionStore;
import vn.gasstation.ingest.persistence.JdbcIngestQuarantineStore;

import java.time.Clock;
import java.time.Instant;
import java.time.ZoneOffset;
import java.util.ArrayList;
import java.util.List;

import static org.assertj.core.api.Assertions.assertThat;
import static org.springframework.test.web.servlet.request.MockMvcRequestBuilders.post;
import static org.springframework.test.web.servlet.result.MockMvcResultMatchers.jsonPath;
import static org.springframework.test.web.servlet.result.MockMvcResultMatchers.status;

/**
 * Đầu-cuối THẬT trên Postgres thật, schema riêng (tạo rồi xoá) — giống {@code JdbcDeviceReconciliationStoreIT}.
 * Đi qua ĐÚNG lớp HTTP thật (IngestRawBodyFilter -> IngestController -> IngestService thật, không mock service)
 * bằng {@code MockMvc.standaloneSetup()} (không cần nạp ApplicationContext — repo này cố tình không dùng
 * {@code @SpringBootTest}, xem IngestApiTest/IngestServiceTest). Chỉ {@link AlertChannel} là giả (bắt lại tin
 * nhắn thay vì gọi Telegram thật).
 *
 * <p>Bật bằng: {@code GAS_IT_DB_URL=... GAS_IT_DB_USER=... GAS_IT_DB_PASSWORD=... mvn test -Dtest=IngestEndToEndIT}
 */
@EnabledIfEnvironmentVariable(named = "GAS_IT_DB_URL", matches = ".+")
class IngestEndToEndIT {
    private static final String SCHEMA = "it_ingest_e2e";
    private static DriverManagerDataSource ds;
    private static MockMvc mvc;
    private static List<String> sentAlerts;
    private static String apiKey;

    @BeforeAll
    static void setUp() {
        String url = System.getenv("GAS_IT_DB_URL");
        ds = new DriverManagerDataSource(url, System.getenv("GAS_IT_DB_USER"), System.getenv("GAS_IT_DB_PASSWORD"));
        JdbcClient.create(ds).sql("DROP SCHEMA IF EXISTS " + SCHEMA + " CASCADE").update();
        Flyway.configure().dataSource(ds).schemas(SCHEMA).createSchemas(true).load().migrate();   // V1..V7 thật
        JdbcClient jdbc = JdbcClient.create(new DriverManagerDataSource(
            url + (url.contains("?") ? "&" : "?") + "currentSchema=" + SCHEMA,
            System.getenv("GAS_IT_DB_USER"), System.getenv("GAS_IT_DB_PASSWORD")));

        sentAlerts = new ArrayList<>();
        AlertChannel alertChannel = text -> { sentAlerts.add(text); return true; };
        ObjectProvider<AlertChannel> alertProvider = new ObjectProvider<>() {
            @Override public AlertChannel getIfAvailable() { return alertChannel; }
        };
        IngestService service = new IngestService(
            new JdbcDeviceCredentialStore(jdbc), new JdbcDeviceTransactionStore(jdbc),
            new JdbcIngestQuarantineStore(jdbc), new JdbcDeviceReconciliationStore(jdbc),
            new com.fasterxml.jackson.databind.ObjectMapper(),
            Clock.fixed(Instant.parse("2026-12-20T13:00:00Z"), ZoneOffset.UTC), null, alertProvider);
        apiKey = service.register("E2E", null);

        mvc = MockMvcBuilders.standaloneSetup(new IngestController(service))
            .addFilter(new IngestRawBodyFilter())
            .setControllerAdvice(new IngestExceptionHandler())
            .build();
    }

    @AfterAll
    static void tearDown() {
        JdbcClient.create(ds).sql("DROP SCHEMA IF EXISTS " + SCHEMA + " CASCADE").update();
    }

    private static String jdbcUrlForSchema() {
        String url = System.getenv("GAS_IT_DB_URL");
        return url + (url.contains("?") ? "&" : "?") + "currentSchema=" + SCHEMA;
    }

    @Test
    void postsNormalAndGapFillTransactionWithFirmwareContentType() throws Exception {
        // Thân JSON đúng format firmware thật gửi (fw_logic.cpp buildTxnJson/buildGapTxnJson), Content-Type
        // đúng những gì buildRequestHeader() đặt — "application/json", KHÔNG phải form-urlencoded (đó là lỗi
        // relay/curl, không phải thứ firmware tự gửi — CLAUDE.md §12.9).
        String normal = "{\"stationId\":\"E2E\",\"dispenser\":\"01\",\"pumpCode\":\"123\","
            + "\"deviceTxId\":\"E2E-01-123\",\"fuelType\":\"RON 95-III\",\"unitPrice\":20000,\"volume\":6.45,"
            + "\"amount\":129000,\"finishedAt\":\"2026-12-20T20:00:00+07:00\"}";
        String gapFill = "{\"stationId\":\"E2E\",\"dispenser\":\"01\",\"pumpCode\":\"124\","
            + "\"deviceTxId\":\"E2E-01-124\",\"fuelType\":\"RON 95-III\",\"unitPrice\":50000,\"volume\":16.71,"
            + "\"amount\":835250,\"finishedAt\":null,\"gapFill\":true,\"gapReason\":\"immediate\","
            + "\"gapMeta\":{\"lastActiveAmount\":835000,\"lastActiveVolume\":16.70}}";

        mvc.perform(post("/api/v1/ingest/transaction")
                .header(IngestController.API_KEY_HEADER, apiKey).header(IngestController.STATION_HEADER, "E2E")
                .contentType(MediaType.APPLICATION_JSON).content(normal))
            .andExpect(status().isOk())
            .andExpect(jsonPath("$.status").value("STORED"))
            .andExpect(jsonPath("$.deviceTxId").value("E2E-01-123"));

        mvc.perform(post("/api/v1/ingest/transaction")
                .header(IngestController.API_KEY_HEADER, apiKey).header(IngestController.STATION_HEADER, "E2E")
                .contentType(MediaType.APPLICATION_JSON).content(gapFill))
            .andExpect(status().isOk())
            .andExpect(jsonPath("$.status").value("STORED"))
            .andExpect(jsonPath("$.deviceTxId").value("E2E-01-124"));

        // 2 dòng thật trong DB (đọc trực tiếp bằng SQL, không qua store — xác nhận tới tận đáy).
        JdbcClient check = JdbcClient.create(new DriverManagerDataSource(jdbcUrlForSchema(),
            System.getenv("GAS_IT_DB_USER"), System.getenv("GAS_IT_DB_PASSWORD")));
        long count = check.sql("SELECT count(*) FROM device_transaction WHERE station_code = 'E2E'")
            .query(Long.class).single();
        assertThat(count).isEqualTo(2);
        long gapFillCount = check.sql("SELECT count(*) FROM device_transaction WHERE station_code = 'E2E' AND gap_fill")
            .query(Long.class).single();
        assertThat(gapFillCount).isEqualTo(1);
        String gapReason = check.sql("SELECT gap_reason FROM device_transaction WHERE device_tx_id = 'E2E-01-124'")
            .query(String.class).single();
        assertThat(gapReason).isEqualTo("immediate");

        // Đúng 1 tin Telegram — chỉ cho giao dịch bù, KHÔNG cho giao dịch thường.
        assertThat(sentAlerts).hasSize(1);
        assertThat(sentAlerts.get(0)).contains("BÙ", "E2E", "immediate");
    }
}
