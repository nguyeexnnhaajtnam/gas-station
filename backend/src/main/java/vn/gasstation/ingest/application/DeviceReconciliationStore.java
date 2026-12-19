package vn.gasstation.ingest.application;

import vn.gasstation.ingest.domain.DeviceReconciliation;
import java.util.List;

public interface DeviceReconciliationStore {
    /** @return false nếu (stationCode, reconId) đã có — thiết bị gửi lại sau khi mất phản hồi. */
    boolean insertIfAbsent(DeviceReconciliation r, String rawPayload);
    List<DeviceReconciliation> list(String stationCode, int limit);
    /** @return false nếu không có biên bản id này của thiết bị này. */
    boolean resolve(String stationCode, long id, String by, String note);
}
