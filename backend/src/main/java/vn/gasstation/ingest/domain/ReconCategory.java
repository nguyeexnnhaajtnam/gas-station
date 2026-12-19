package vn.gasstation.ingest.domain;

/**
 * Hướng của độ lệch đối soát — KHÔNG gộp thành |delta| (CLAUDE.md §7b review).
 * MISSING: đồng hồ tổng chạy nhiều hơn số lít đã ghi = THIẾU giao dịch, nghi mất tiền (gấp).
 * EXCESS: ghi nhiều hơn đồng hồ = đếm dư. REVIEW: đồng hồ reset / trạng thái lạ — cần người xem.
 */
public enum ReconCategory {
    OK, MISSING, EXCESS, REVIEW;

    public static ReconCategory of(String status, Long diffMl) {
        if (status == null) return REVIEW;
        return switch (status) {
            case "OK" -> OK;
            case "MISSING", "DOWNTIME_GAP" -> MISSING;
            case "EXCESS" -> EXCESS;
            // firmware 0.3.0 gửi MISMATCH chưa tách hướng -> theo dấu diffMl
            case "MISMATCH" -> diffMl == null || diffMl == 0 ? REVIEW : diffMl > 0 ? MISSING : EXCESS;
            default -> REVIEW;
        };
    }
}
