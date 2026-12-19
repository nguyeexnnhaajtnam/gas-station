package vn.gasstation.ingest.domain;

import java.time.OffsetDateTime;

/**
 * Biên bản đối soát của một trụ trong một cửa sổ: Δ đồng hồ tổng (meterMl) so với Σ lít các giao dịch
 * thiết bị đã chốt (recordedMl). {@code diffMl > 0} = THIẾU data (MISSING), {@code < 0} = dư (EXCESS).
 * Khoá idempotent = (stationCode, reconId), reconId = <station>-<trụ>-W<windowIndex>.
 */
public record DeviceReconciliation(long id, String stationCode, String reconId, String dispenser, String status,
                                   ReconCategory category, Long windowIndex, Boolean afterReboot, Boolean forced,
                                   Long meterMl, Long recordedMl, Long diffMl, Integer sales, Long counterDelta,
                                   Long totalStart, Long totalEnd, Integer totalDecimals,
                                   OffsetDateTime windowFrom, OffsetDateTime windowTo,
                                   OffsetDateTime receivedAt, boolean resolved,
                                   OffsetDateTime resolvedAt, String resolvedBy, String resolvedNote) {
    public boolean isIssue() { return category != ReconCategory.OK; }
}
