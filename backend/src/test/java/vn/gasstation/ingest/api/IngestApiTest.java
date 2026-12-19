package vn.gasstation.ingest.api;

import org.junit.jupiter.api.Test;
import org.springframework.beans.factory.annotation.Autowired;
import org.springframework.boot.test.autoconfigure.web.servlet.WebMvcTest;
import org.springframework.context.annotation.Import;
import org.springframework.http.MediaType;
import org.springframework.test.context.bean.override.mockito.MockitoBean;
import org.springframework.test.web.servlet.MockMvc;
import vn.gasstation.auth.application.AccessTokenService;
import vn.gasstation.infrastructure.config.SecurityConfig;
import vn.gasstation.ingest.application.DeviceAuthenticationException;
import vn.gasstation.ingest.application.IngestOutcome;
import vn.gasstation.ingest.application.IngestResult;
import vn.gasstation.ingest.application.IngestService;

import java.util.List;

import static org.mockito.ArgumentMatchers.*;
import static org.mockito.Mockito.*;
import static org.springframework.test.web.servlet.request.MockMvcRequestBuilders.get;
import static org.springframework.test.web.servlet.request.MockMvcRequestBuilders.post;
import static org.springframework.test.web.servlet.result.MockMvcResultMatchers.*;

@WebMvcTest(controllers = {IngestController.class, DeviceAdminController.class},
    properties = "app.cors-origins=http://localhost:4200")
@Import({SecurityConfig.class, AccessTokenService.class, IngestExceptionHandler.class, IngestRawBodyFilter.class})
class IngestApiTest {
    @Autowired MockMvc mvc;
    @MockitoBean IngestService service;

    @Test
    void ingestNeedsNoBearerAndPassesRawBytesAndHeaders() throws Exception {
        when(service.ingest(eq("k"), eq("ST01"), any())).thenReturn(new IngestOutcome(IngestResult.STORED, "ST01-01-1", List.of(), null));
        mvc.perform(post("/api/v1/ingest/transaction").header("X-Api-Key", "k").header("X-Station-Id", "ST01")
                .contentType(MediaType.APPLICATION_JSON).content("{\"x\":1}"))
            .andExpect(status().isOk())
            .andExpect(jsonPath("$.ok").value(true))
            .andExpect(jsonPath("$.status").value("STORED"))
            .andExpect(jsonPath("$.duplicate").value(false));
        verify(service).ingest("k", "ST01", "{\"x\":1}".getBytes());
    }

    @Test
    void brokenBodyStillReachesServiceAndGets200() throws Exception {
        when(service.ingest(any(), any(), any())).thenReturn(new IngestOutcome(IngestResult.QUARANTINED, null, List.of("invalid JSON"), 7L));
        // không Content-Type, byte không phải UTF-8: trước đây 415/400, giờ phải tới được service
        mvc.perform(post("/api/v1/ingest/transaction").header("X-Api-Key", "k").header("X-Station-Id", "ST01")
                .content(new byte[]{'{', (byte) 0xE1, '}'}))
            .andExpect(status().isOk())
            .andExpect(jsonPath("$.status").value("QUARANTINED"))
            .andExpect(jsonPath("$.quarantineId").value(7));
    }

    @Test
    void badKeyIs401() throws Exception {
        when(service.ingest(any(), any(), any())).thenThrow(new DeviceAuthenticationException());
        mvc.perform(post("/api/v1/ingest/transaction").header("X-Api-Key", "bad").content("{}"))
            .andExpect(status().isUnauthorized()).andExpect(jsonPath("$.code").value("DEVICE_UNAUTHORIZED"));
    }

    @Test
    void heartbeatNeedsNoBearer() throws Exception {
        mvc.perform(post("/api/v1/ingest/heartbeat").header("X-Api-Key", "k").header("X-Station-Id", "ST01")
                .content("{\"bad\":1}"))
            .andExpect(status().isOk()).andExpect(jsonPath("$.ok").value(true));
        verify(service).heartbeat("k", "ST01", "{\"bad\":1}".getBytes());
    }

    @Test
    void deviceAdminRequiresBearer() throws Exception {
        mvc.perform(get("/api/v1/devices")).andExpect(status().isUnauthorized());
        mvc.perform(get("/api/v1/devices/ST01/quarantine")).andExpect(status().isUnauthorized());
        mvc.perform(post("/api/v1/devices").contentType(MediaType.APPLICATION_JSON)
            .content("{\"stationCode\":\"ST01\"}")).andExpect(status().isUnauthorized());
        verifyNoInteractions(service);
    }

    @Test
    void reconciliationNeedsNoBearerAndReturnsReconId() throws Exception {
        when(service.reconciliation(eq("k"), eq("ST01"), any()))
            .thenReturn(new IngestOutcome(IngestResult.STORED, "ST01-01-W1", List.of(), null));
        mvc.perform(post("/api/v1/ingest/reconciliation").header("X-Api-Key", "k").header("X-Station-Id", "ST01")
                .content("{\"status\":\"MISMATCH\"}"))
            .andExpect(status().isOk())
            .andExpect(jsonPath("$.ok").value(true))
            .andExpect(jsonPath("$.reconId").value("ST01-01-W1"))
            .andExpect(jsonPath("$.status").value("STORED"));
    }

    @Test
    void resolveNeedsBearer() throws Exception {
        mvc.perform(post("/api/v1/devices/ST01/reconciliation/1/resolve").content("{}").contentType(MediaType.APPLICATION_JSON))
            .andExpect(status().isUnauthorized());
        verifyNoInteractions(service);
    }

    @Test
    void formUrlencodedBodyReachesServiceByteForByte() throws Exception {
        // relay/curl gửi sai Content-Type: trước đây body bị dựng lại từ tham số form (URL-encode) -> JSON hỏng -> mất data
        String json = "{\"stationId\":\"ST01\",\"fuelType\":\"A+B & C=D\",\"amount\":120000}";
        when(service.ingest(any(), any(), any())).thenReturn(new IngestOutcome(IngestResult.STORED, "ST01-01-1", List.of(), null));
        mvc.perform(post("/api/v1/ingest/transaction").header("X-Api-Key", "k").header("X-Station-Id", "ST01")
                .contentType(MediaType.APPLICATION_FORM_URLENCODED).content(json))
            .andExpect(status().isOk());
        verify(service).ingest("k", "ST01", json.getBytes(java.nio.charset.StandardCharsets.UTF_8));
    }

    @Test
    void textPlainAndMissingContentTypeAlsoRaw() throws Exception {
        when(service.reconciliation(any(), any(), any())).thenReturn(new IngestOutcome(IngestResult.STORED, "ST01-01-W1", List.of(), null));
        mvc.perform(post("/api/v1/ingest/reconciliation").header("X-Api-Key", "k").header("X-Station-Id", "ST01")
                .contentType(MediaType.TEXT_PLAIN).content("{\"status\":\"OK\"}"))
            .andExpect(status().isOk());
        verify(service).reconciliation("k", "ST01", "{\"status\":\"OK\"}".getBytes(java.nio.charset.StandardCharsets.UTF_8));
    }
}
