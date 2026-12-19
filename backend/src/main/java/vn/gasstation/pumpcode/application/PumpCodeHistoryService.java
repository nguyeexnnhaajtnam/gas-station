package vn.gasstation.pumpcode.application;

import org.slf4j.Logger;
import org.slf4j.LoggerFactory;
import org.springframework.beans.factory.ObjectProvider;
import org.springframework.data.domain.Page;
import org.springframework.data.domain.PageImpl;
import org.springframework.data.domain.PageRequest;
import org.springframework.stereotype.Service;
import vn.gasstation.pumpcode.domain.PumpCodeHistory;
import vn.gasstation.station.application.ActiveStationProvider;

import java.util.ArrayList;
import java.util.List;
import java.util.Optional;

/**
 * Lịch sử mã bơm của trạm đang chọn = lịch sử SeenPro (cũ) ghép với giao dịch SEENGATE gửi thẳng về (mới),
 * theo đúng thứ tự sắp xếp màn hình yêu cầu.
 *
 * <p>Trạm không có giao dịch thiết bị khớp bộ lọc -> gọi thẳng SeenPro, hành vi y như trước khi có ingest.
 *
 * <p>Có giao dịch thiết bị: để trả trang p (cỡ n) cần (p+1)·n dòng đầu của MỖI nguồn rồi trộn. SeenPro chỉ phân trang
 * kiểu (page,size) nên phải đọc các trang 0..p của nó (p+1 lần gọi); thiết bị đọc bằng một câu SQL LIMIT.
 *
 * <p>HƯỚNG ĐI (chưa làm): trạm đã chuyển sang SEENGATE thì lịch sử SeenPro đóng băng -> snapshot một lần vào DB
 * rồi đọc DB thay vì scrape live mỗi lần. Xem docs/architecture.md, mục "snapshot lịch sử SeenPro".
 */
@Service
public class PumpCodeHistoryService {
    private static final Logger log = LoggerFactory.getLogger(PumpCodeHistoryService.class);
    private final PumpCodeHistoryProvider legacy;
    private final DevicePumpCodeHistorySource devices;
    private final ObjectProvider<ActiveStationProvider> activeStation;

    public PumpCodeHistoryService(PumpCodeHistoryProvider legacy, DevicePumpCodeHistorySource devices,
                                  ObjectProvider<ActiveStationProvider> activeStation) {
        this.legacy = legacy;
        this.devices = devices;
        this.activeStation = activeStation;
    }

    public Page<PumpCodeHistory> search(PumpCodeHistorySearchRequest request) {
        log.info("[BUSINESS] event=pump-code.history.search.start page={} size={}", request.page(), request.size());
        Optional<String> station = Optional.ofNullable(activeStation.getIfAvailable())
            .flatMap(ActiveStationProvider::activeStationId);
        long deviceTotal = station.map(id -> devices.count(id, request)).orElse(0L);

        Page<PumpCodeHistory> result = deviceTotal == 0 ? legacy.find(request) : merged(station.get(), request, deviceTotal);
        log.info("[BUSINESS] event=pump-code.history.search.completed count={} totalItems={} page={} deviceItems={}",
            result.getNumberOfElements(), result.getTotalElements(), result.getNumber(), deviceTotal);
        return result;
    }

    private Page<PumpCodeHistory> merged(String stationId, PumpCodeHistorySearchRequest request, long deviceTotal) {
        var order = PumpCodeHistoryOrder.parse(request.sort()).comparator();
        int window = Math.multiplyExact(request.page() + 1, request.size());

        var legacyItems = new ArrayList<PumpCodeHistory>(window);
        long legacyTotal = 0;
        for (int p = 0; p <= request.page(); p++) {
            Page<PumpCodeHistory> chunk = legacy.find(request.withPage(p));
            legacyItems.addAll(chunk.getContent());
            legacyTotal = chunk.getTotalElements();
            if (!chunk.hasNext() || chunk.getNumberOfElements() == 0) break;
        }
        // Chưa xác nhận SeenPro hiểu tham số sắp xếp ("sx") -> tự sắp lại cửa sổ (ổn định, không đổi gì nếu đã đúng thứ tự).
        legacyItems.sort(order);

        List<PumpCodeHistory> deviceItems = devices.find(stationId, request, 0, window);
        var content = PumpCodeHistoryMerger.mergePage(legacyItems, deviceItems, order, request.page(), request.size());
        return new PageImpl<>(content, PageRequest.of(request.page(), request.size()), legacyTotal + deviceTotal);
    }
}
