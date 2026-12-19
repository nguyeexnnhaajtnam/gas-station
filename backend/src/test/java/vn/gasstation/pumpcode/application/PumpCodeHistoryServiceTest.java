package vn.gasstation.pumpcode.application;

import org.junit.jupiter.api.Test;
import org.springframework.beans.factory.support.StaticListableBeanFactory;
import org.springframework.data.domain.Page;
import org.springframework.data.domain.PageImpl;
import org.springframework.data.domain.PageRequest;
import vn.gasstation.pumpcode.domain.HistorySource;
import vn.gasstation.pumpcode.domain.InvoiceStatus;
import vn.gasstation.pumpcode.domain.PumpCodeHistory;
import vn.gasstation.station.application.ActiveStationProvider;

import java.math.BigDecimal;
import java.time.LocalDate;
import java.time.OffsetDateTime;
import java.util.ArrayList;
import java.util.Comparator;
import java.util.List;
import java.util.Optional;

import static org.assertj.core.api.Assertions.assertThat;

class PumpCodeHistoryServiceTest {
    private static final LocalDate DAY = LocalDate.of(2026, 12, 4);

    private static PumpCodeHistory row(String code, int hour, int minute, long amount, HistorySource source) {
        return new PumpCodeHistory(code, "01", "RON 95-III", new BigDecimal("21500"), BigDecimal.ONE,
            BigDecimal.valueOf(amount), OffsetDateTime.parse(String.format("2026-12-04T%02d:%02d:00+07:00", hour, minute)),
            null, InvoiceStatus.NOT_ISSUED, null, source);
    }

    /** SeenPro giả: phân trang (page,size) trên danh sách cố định, đếm số lần gọi. */
    static final class FakeLegacy implements PumpCodeHistoryProvider {
        final List<PumpCodeHistory> all;
        int calls;
        FakeLegacy(List<PumpCodeHistory> all) { this.all = all; }
        public Page<PumpCodeHistory> find(PumpCodeHistorySearchRequest r) {
            calls++;
            int from = Math.min(r.page() * r.size(), all.size()), to = Math.min(from + r.size(), all.size());
            return new PageImpl<>(all.subList(from, to), PageRequest.of(r.page(), r.size()), all.size());
        }
    }

    /** Nguồn thiết bị giả: lọc theo trạm rồi sắp theo đúng thứ tự yêu cầu (như SQL). */
    static final class FakeDevices implements DevicePumpCodeHistorySource {
        final String station;
        final List<PumpCodeHistory> rows;
        FakeDevices(String station, List<PumpCodeHistory> rows) { this.station = station; this.rows = rows; }
        public long count(String stationId, PumpCodeHistorySearchRequest r) { return station.equals(stationId) ? rows.size() : 0; }
        public List<PumpCodeHistory> find(String stationId, PumpCodeHistorySearchRequest r, long offset, int limit) {
            if (!station.equals(stationId)) return List.of();
            var sorted = new ArrayList<>(rows);
            sorted.sort(PumpCodeHistoryOrder.parse(r.sort()).comparator());
            return sorted.stream().skip(offset).limit(limit).toList();
        }
    }

    private static PumpCodeHistoryService service(FakeLegacy legacy, FakeDevices devices, String active) {
        var beans = new StaticListableBeanFactory();
        if (active != null) beans.addBean("active", (ActiveStationProvider) () -> Optional.of(active));
        return new PumpCodeHistoryService(legacy, devices, beans.getBeanProvider(ActiveStationProvider.class));
    }

    private static PumpCodeHistorySearchRequest request(String sort, int page, int size) {
        return new PumpCodeHistorySearchRequest(DAY, DAY, null, null, null, null, null, null, sort, page, size);
    }

    private static List<PumpCodeHistory> legacyNewestFirst() {
        var list = new ArrayList<PumpCodeHistory>();
        for (int m = 50; m >= 0; m -= 10) list.add(row("S" + m, 8, m, 1000 + m, HistorySource.SEENPRO));   // 08:50 .. 08:00
        return list;
    }

    private static List<PumpCodeHistory> deviceRows() {
        return List.of(row("D1", 8, 55, 5, HistorySource.DEVICE), row("D2", 8, 25, 99999, HistorySource.DEVICE),
            row("D3", 7, 0, 7, HistorySource.DEVICE));
    }

    @Test
    void stationWithoutDeviceDataIsPurePassThrough() {
        var legacy = new FakeLegacy(legacyNewestFirst());
        var page = service(legacy, new FakeDevices("other-station", deviceRows()), "st-1").search(request(null, 1, 2));
        assertThat(page.getContent()).extracting(PumpCodeHistory::pumpCode).containsExactly("S30", "S20");
        assertThat(legacy.calls).isEqualTo(1);
    }

    @Test
    void noActiveStationIsPurePassThrough() {
        var legacy = new FakeLegacy(legacyNewestFirst());
        assertThat(service(legacy, new FakeDevices("st-1", deviceRows()), null).search(request(null, 0, 3)).getContent())
            .allMatch(r -> r.source() == HistorySource.SEENPRO);
    }

    @Test
    void mergesNewestFirstAcrossPages() {
        var all = new ArrayList<PumpCodeHistory>();
        for (int p = 0; p < 4; p++) {
            all.addAll(service(new FakeLegacy(legacyNewestFirst()), new FakeDevices("st-1", deviceRows()), "st-1")
                .search(request("finishedAt,desc", p, 3)).getContent());
        }
        assertThat(all).extracting(PumpCodeHistory::pumpCode)
            .containsExactly("D1", "S50", "S40", "S30", "D2", "S20", "S10", "S0", "D3");
        assertThat(all).isSortedAccordingTo(Comparator.comparing(PumpCodeHistory::finishedAt).reversed());
    }

    @Test
    void totalsAddUp() {
        var page = service(new FakeLegacy(legacyNewestFirst()), new FakeDevices("st-1", deviceRows()), "st-1")
            .search(request(null, 0, 4));
        assertThat(page.getTotalElements()).isEqualTo(9);
        assertThat(page.getTotalPages()).isEqualTo(3);
    }

    @Test
    void mergesOldestFirstAndByAmount() {
        var oldest = service(new FakeLegacy(legacyNewestFirst().reversed()), new FakeDevices("st-1", deviceRows()), "st-1")
            .search(request("finishedAt,asc", 0, 3)).getContent();
        assertThat(oldest).extracting(PumpCodeHistory::pumpCode).containsExactly("D3", "S0", "S10");

        var byAmount = service(new FakeLegacy(legacyNewestFirst()), new FakeDevices("st-1", deviceRows()), "st-1")
            .search(request("amount,desc", 0, 2)).getContent();
        assertThat(byAmount).extracting(PumpCodeHistory::pumpCode).containsExactly("D2", "S50");
    }

    @Test
    void legacyWindowIsReorderedWhenSeenProIgnoresSort() {
        // SeenPro trả cũ->mới dù màn hình xin mới->cũ: kết quả vẫn phải mới->cũ
        var page = service(new FakeLegacy(legacyNewestFirst().reversed()), new FakeDevices("st-1", deviceRows()), "st-1")
            .search(request("finishedAt,desc", 0, 3)).getContent();
        assertThat(page).isSortedAccordingTo(Comparator.comparing(PumpCodeHistory::finishedAt).reversed());
        assertThat(page.getFirst().pumpCode()).isEqualTo("D1");
    }

    @Test
    void readsOnlyAsManyLegacyPagesAsNeeded() {
        var legacy = new FakeLegacy(legacyNewestFirst());
        service(legacy, new FakeDevices("st-1", deviceRows()), "st-1").search(request(null, 1, 2));
        assertThat(legacy.calls).isEqualTo(2);   // trang 0 và 1 của SeenPro cho trang 1 đã ghép
    }
}
