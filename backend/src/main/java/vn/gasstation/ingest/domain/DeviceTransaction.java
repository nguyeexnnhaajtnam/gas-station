package vn.gasstation.ingest.domain;

import java.math.BigDecimal;
import java.time.Instant;
import java.time.OffsetDateTime;

/**
 * One completed pump transaction reported by a SEENGATE master.
 * {@code finishedAt} comes from the device clock; {@code receivedAt} is stamped by the server (null before storing).
 *
 * <p>{@code gapFill}: firmware 0.7.0+ tự dựng giao dịch này từ chênh đồng hồ tổng (không đọc được số thật từ
 * màn hình trụ) thay vì chờ 15 phút để chỉ ra một biên bản đối soát — CLAUDE.md §14 mục 12/14.13. Gửi tới CÙNG
 * endpoint, không phải một loại bản ghi riêng; {@code deviceTxId} vẫn duy nhất (seq riêng mỗi trụ) nên không
 * bao giờ trùng/gộp với giao dịch thường. {@code gapReason} do thiết bị tự đặt ("immediate" | "boot" | ...),
 * không whitelist cứng ở backend. {@code gapMetaAmount}/{@code gapMetaVolume}: ảnh chụp lần đọc "đang bơm"
 * cuối trước khi mất số, nếu thiết bị có gửi kèm (không phải lúc nào cũng có — vd phát hiện ngay lúc khởi động).
 */
public record DeviceTransaction(String deviceTxId, String stationCode, String dispenser, String pumpCode,
                                String fuelType, BigDecimal unitPrice, BigDecimal volume, BigDecimal amount,
                                OffsetDateTime finishedAt, Instant receivedAt, boolean gapFill, String gapReason,
                                BigDecimal gapMetaAmount, BigDecimal gapMetaVolume) {

    /** True when both describe the same sale (ignores server-side receivedAt and numeric scale). */
    public boolean sameSaleAs(DeviceTransaction other) {
        return deviceTxId.equals(other.deviceTxId) && stationCode.equals(other.stationCode)
            && dispenser.equals(other.dispenser) && pumpCode.equals(other.pumpCode)
            && unitPrice.compareTo(other.unitPrice) == 0 && volume.compareTo(other.volume) == 0
            && amount.compareTo(other.amount) == 0;
    }
}
