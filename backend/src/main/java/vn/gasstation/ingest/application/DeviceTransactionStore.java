package vn.gasstation.ingest.application;

import vn.gasstation.ingest.domain.DeviceTransaction;
import java.util.List;
import java.util.Optional;

public interface DeviceTransactionStore {
    /**
     * @param normalizationNotes null nếu payload không phải sửa gì
     * @param rawPayload         byte gốc, chỉ truyền khi có chuẩn hoá (để đối chiếu)
     * @return true if inserted, false if a row with the same deviceTxId already exists.
     */
    boolean insertIfAbsent(DeviceTransaction transaction, String normalizationNotes, byte[] rawPayload);
    Optional<DeviceTransaction> find(String deviceTxId);
    List<DeviceTransaction> recent(String stationCode, int limit);
}
