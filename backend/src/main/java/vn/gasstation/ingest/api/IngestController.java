package vn.gasstation.ingest.api;

import org.springframework.web.bind.annotation.*;
import vn.gasstation.ingest.application.IngestOutcome;
import vn.gasstation.ingest.application.IngestResult;
import vn.gasstation.ingest.application.IngestService;

import java.util.List;

/**
 * Called by SEENGATE masters over plain HTTP (via relay in production). Authenticated by X-Api-Key (+ X-Station-Id).
 * Body nhận dạng byte thô: không phụ thuộc Content-Type, không để Jackson từ chối UTF-8 hỏng trước khi service kịp cứu.
 * Thiết bị đã xác thực luôn nhận 200 (xem {@link IngestResult}); 401 chỉ khi sai danh tính.
 */
@RestController
@RequestMapping("/api/v1/ingest")
public class IngestController {
    public static final String API_KEY_HEADER = "X-Api-Key";
    public static final String STATION_HEADER = "X-Station-Id";
    private final IngestService service;

    public IngestController(IngestService service) { this.service = service; }

    @PostMapping("/transaction")
    public IngestResponse transaction(@RequestHeader(name = API_KEY_HEADER, required = false) String apiKey,
                                      @RequestHeader(name = STATION_HEADER, required = false) String station,
                                      @RequestBody(required = false) byte[] body) {
        IngestOutcome outcome = service.ingest(apiKey, station, body);
        return new IngestResponse(true, outcome.result() == IngestResult.DUPLICATE, outcome.result(),
            outcome.deviceTxId(), outcome.notes(), outcome.quarantineId());
    }

    @PostMapping("/heartbeat")
    public HeartbeatResponse heartbeat(@RequestHeader(name = API_KEY_HEADER, required = false) String apiKey,
                                       @RequestHeader(name = STATION_HEADER, required = false) String station,
                                       @RequestBody(required = false) byte[] body) {
        service.heartbeat(apiKey, station, body);
        return new HeartbeatResponse(true);
    }

    /** Biên bản đối soát lệch từ thiết bị (đồng hồ tổng vs Σ giao dịch). Cùng quy tắc 200/401 như /transaction. */
    @PostMapping("/reconciliation")
    public ReconciliationResponse reconciliation(@RequestHeader(name = API_KEY_HEADER, required = false) String apiKey,
                                                 @RequestHeader(name = STATION_HEADER, required = false) String station,
                                                 @RequestBody(required = false) byte[] body) {
        IngestOutcome outcome = service.reconciliation(apiKey, station, body);
        return new ReconciliationResponse(true, outcome.result() == IngestResult.DUPLICATE, outcome.result(),
            outcome.deviceTxId(), outcome.notes(), outcome.quarantineId());
    }

    public record ReconciliationResponse(boolean ok, boolean duplicate, IngestResult status, String reconId,
                                         List<String> notes, Long quarantineId) {}
    public record IngestResponse(boolean ok, boolean duplicate, IngestResult status, String deviceTxId,
                                 List<String> notes, Long quarantineId) {}
    public record HeartbeatResponse(boolean ok) {}
}
