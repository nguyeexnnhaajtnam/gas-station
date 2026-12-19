package vn.gasstation.ingest.application;

import vn.gasstation.ingest.domain.DeviceCredential;
import vn.gasstation.ingest.domain.DeviceStatus;
import vn.gasstation.ingest.domain.StationBinding;
import java.util.List;
import java.util.Optional;

public interface DeviceCredentialStore {
    Optional<DeviceCredential> find(String stationCode);
    /** Insert or replace (re-registering a station rotates its key). */
    void save(DeviceCredential credential);
    /** Gắn/gỡ trạm (stationRef null = gỡ). @return false nếu thiết bị chưa đăng ký. Không đổi apiKey. */
    boolean bindStation(StationBinding binding);
    /** Thiết bị vừa liên lạc (giao dịch hoặc heartbeat). */
    void touch(String stationCode);
    void recordHeartbeat(String stationCode, String firmwareVersion, Integer queued, Integer bad, String rawHeartbeat);
    List<DeviceStatus> statuses();
}
