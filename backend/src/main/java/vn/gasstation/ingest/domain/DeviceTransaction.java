package vn.gasstation.ingest.domain;

import java.math.BigDecimal;
import java.time.Instant;
import java.time.OffsetDateTime;

/**
 * One completed pump transaction reported by a SEENGATE master.
 * {@code finishedAt} comes from the device clock; {@code receivedAt} is stamped by the server (null before storing).
 */
public record DeviceTransaction(String deviceTxId, String stationCode, String dispenser, String pumpCode,
                                String fuelType, BigDecimal unitPrice, BigDecimal volume, BigDecimal amount,
                                OffsetDateTime finishedAt, Instant receivedAt) {

    /** True when both describe the same sale (ignores server-side receivedAt and numeric scale). */
    public boolean sameSaleAs(DeviceTransaction other) {
        return deviceTxId.equals(other.deviceTxId) && stationCode.equals(other.stationCode)
            && dispenser.equals(other.dispenser) && pumpCode.equals(other.pumpCode)
            && unitPrice.compareTo(other.unitPrice) == 0 && volume.compareTo(other.volume) == 0
            && amount.compareTo(other.amount) == 0;
    }
}
