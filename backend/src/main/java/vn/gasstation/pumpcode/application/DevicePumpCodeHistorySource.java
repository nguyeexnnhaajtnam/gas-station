package vn.gasstation.pumpcode.application;

import vn.gasstation.pumpcode.domain.PumpCodeHistory;
import java.util.List;

/**
 * Giao dịch SEENGATE gửi thẳng về backend, theo trạm (Station.id gắn qua device_credential.station_ref).
 * Áp cùng bộ lọc và cùng thứ tự sắp xếp với màn hình lịch sử mã bơm.
 */
public interface DevicePumpCodeHistorySource {
    long count(String stationId, PumpCodeHistorySearchRequest request);
    /** {@code limit} dòng đầu tiên theo {@code request.sort()}, bắt đầu từ {@code offset}. */
    List<PumpCodeHistory> find(String stationId, PumpCodeHistorySearchRequest request, long offset, int limit);
}
