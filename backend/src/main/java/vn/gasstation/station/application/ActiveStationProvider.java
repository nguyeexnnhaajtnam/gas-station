package vn.gasstation.station.application;

import java.util.Optional;

/** Trạm đang được chọn trong phiên làm việc (Station.id). Màn hình theo trạm dùng để định tuyến dữ liệu. */
public interface ActiveStationProvider {
    Optional<String> activeStationId();
}
