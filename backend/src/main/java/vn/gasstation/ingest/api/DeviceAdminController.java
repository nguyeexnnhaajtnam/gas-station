package vn.gasstation.ingest.api;

import jakarta.validation.Valid;
import jakarta.validation.constraints.Max;
import jakarta.validation.constraints.Min;
import jakarta.validation.constraints.NotBlank;
import jakarta.validation.constraints.Size;
import org.springframework.http.HttpStatus;
import org.springframework.web.bind.annotation.*;
import vn.gasstation.ingest.application.IngestService;
import vn.gasstation.ingest.domain.DeviceReconciliation;
import vn.gasstation.ingest.domain.DeviceTransaction;
import vn.gasstation.ingest.domain.QuarantinedPayload;
import vn.gasstation.ingest.domain.StationBinding;
import vn.gasstation.pumpcode.domain.HistorySource;
import vn.gasstation.pumpcode.domain.InvoiceStatus;
import vn.gasstation.pumpcode.domain.PumpCodeHistory;

import java.security.Principal;
import java.time.Instant;
import java.time.OffsetDateTime;
import java.time.ZoneId;
import java.util.List;

/** Operator endpoints (Bearer auth): register SEENGATE devices, check their health, inspect uploads. */
@RestController
@RequestMapping("/api/v1/devices")
public class DeviceAdminController {
    private static final ZoneId VN = ZoneId.of("Asia/Ho_Chi_Minh");
    private final IngestService service;

    public DeviceAdminController(IngestService service) { this.service = service; }

    /** Registers a station code or rotates its key. The returned apiKey goes into /HETHONG/DEVICE.TXT; it is shown only once. */
    @PostMapping
    @ResponseStatus(HttpStatus.CREATED)
    public RegisteredDevice register(@Valid @RequestBody RegisterDeviceRequest request) {
        String apiKey = service.register(request.stationCode(), request.stationRef());
        return new RegisteredDevice(request.stationCode(), apiKey, request.stationCode() + "|" + apiKey);
    }

    /**
     * Gắn thiết bị vào trạm SeenPro mà KHÔNG đổi apiKey. stationRef = Station.id (UUID) hoặc tài khoản trạm SeenPro;
     * rỗng/null = gỡ. Từ lúc gắn, giao dịch của thiết bị (kể cả cũ) hiện ở màn hình lịch sử mã bơm của trạm đó.
     * Đối chiếu danh sách trạm SeenPro thật: không có -> 422 STATION_NOT_FOUND; không đọc được -> 503
     * STATION_SOURCE_UNAVAILABLE. {@code force=true} vẫn gắn với verified=false (cảnh báo STATION_REF_UNVERIFIED).
     */
    @PutMapping("/{stationCode}/station")
    public StationBinding bindStation(@PathVariable String stationCode, @RequestBody BindStationRequest request) {
        return service.bindStation(stationCode, request.stationRef(), Boolean.TRUE.equals(request.force()));
    }

    /** Danh sách thiết bị kèm cảnh báo (DEVICE_BADQ, SERVER_QUARANTINE, RECON_MISSING, RECON_EXCESS, RECON_REVIEW, RECON_QUARANTINE, NO_STATION_REF, STATION_REF_UNVERIFIED, BACKLOG, OFFLINE, NEVER_SEEN). */
    @GetMapping
    public List<DeviceView> list() {
        Instant now = Instant.now();
        return service.devices().stream().map(d -> new DeviceView(d.stationCode(), d.stationRef(), d.stationRefCode(),
            d.stationRefVerified(), d.enabled(),
            d.lastSeenAt(), d.lastHeartbeatAt(), d.firmwareVersion(), d.deviceQueueCount(), d.deviceBadCount(),
            d.serverQuarantineCount(), d.reconMissing(), d.reconExcess(), d.reconReview(), d.reconQuarantineCount(),
            d.alerts(now))).toList();
    }

    @GetMapping("/{stationCode}/transactions")
    public List<PumpCodeHistory> transactions(@PathVariable String stationCode,
                                              @RequestParam(defaultValue = "50") @Min(1) @Max(500) int limit) {
        return service.recent(stationCode, limit).stream().map(DeviceAdminController::toHistory).toList();
    }

    /** Payload đã xác thực nhưng không chuẩn hoá được — cần người xem và nhập tay. */
    @GetMapping("/{stationCode}/quarantine")
    public List<QuarantinedPayload> quarantine(@PathVariable String stationCode,
                                               @RequestParam(defaultValue = "50") @Min(1) @Max(500) int limit) {
        return service.quarantined(stationCode, limit);
    }

    /** Đánh dấu đã xử lý một biên bản đối soát (tắt cảnh báo RECON_*). Body tuỳ chọn: {"note": "..."}. */
    @PostMapping("/{stationCode}/reconciliation/{id}/resolve")
    @ResponseStatus(HttpStatus.NO_CONTENT)
    public void resolveReconciliation(@PathVariable String stationCode, @PathVariable long id,
                                      @RequestBody(required = false) ResolveRequest request, Principal principal) {
        service.resolveReconciliation(stationCode, id, who(principal), request == null ? null : request.note());
    }

    /** Đánh dấu đã xử lý một payload bị cách ly (tắt SERVER_QUARANTINE / RECON_QUARANTINE). */
    @PostMapping("/{stationCode}/quarantine/{id}/resolve")
    @ResponseStatus(HttpStatus.NO_CONTENT)
    public void resolveQuarantine(@PathVariable String stationCode, @PathVariable long id,
                                  @RequestBody(required = false) ResolveRequest request, Principal principal) {
        service.resolveQuarantine(stationCode, id, who(principal), request == null ? null : request.note());
    }

    private static String who(Principal p) {
        String name = p == null ? null : p.getName();
        return name == null || name.isBlank() ? "unknown" : name.substring(0, Math.min(name.length(), 100));
    }

    /** Biên bản đối soát (đồng hồ tổng vs Σ giao dịch thiết bị), mới nhất trước. category MISSING = THIẾU data (gấp). */
    @GetMapping("/{stationCode}/reconciliation")
    public List<DeviceReconciliation> reconciliation(@PathVariable String stationCode,
                                                     @RequestParam(defaultValue = "50") @Min(1) @Max(500) int limit) {
        return service.reconciliations(stationCode, limit);
    }

    static PumpCodeHistory toHistory(DeviceTransaction t) {
        var finished = t.finishedAt() != null ? t.finishedAt() : t.receivedAt().atZone(VN).toOffsetDateTime();
        return new PumpCodeHistory(t.pumpCode(), t.dispenser(), t.fuelType(), t.unitPrice(), t.volume(), t.amount(),
            finished, null, InvoiceStatus.NOT_ISSUED, null, HistorySource.DEVICE);
    }

    public record RegisterDeviceRequest(@NotBlank String stationCode, @Size(max = 64) String stationRef) {}
    public record RegisteredDevice(String stationCode, String apiKey, String deviceTxtFormat) {}
    public record BindStationRequest(@Size(max = 64) String stationRef, Boolean force) {}
    public record DeviceView(String stationCode, String stationRef, String stationRefCode, boolean stationRefVerified,
                             boolean enabled, OffsetDateTime lastSeenAt,
                             OffsetDateTime lastHeartbeatAt, String firmwareVersion, Integer deviceQueueCount,
                             Integer deviceBadCount, long serverQuarantineCount, long reconMissing, long reconExcess,
                             long reconReview, long reconQuarantineCount, List<String> alerts) {}
    public record ResolveRequest(@Size(max = 1000) String note) {}
}
