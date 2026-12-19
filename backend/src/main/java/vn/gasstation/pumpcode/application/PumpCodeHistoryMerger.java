package vn.gasstation.pumpcode.application;

import vn.gasstation.pumpcode.domain.PumpCodeHistory;

import java.util.ArrayList;
import java.util.Comparator;
import java.util.List;

/** Trộn hai danh sách đã sắp xếp theo cùng thứ tự (merge của merge-sort) rồi cắt ra một trang. Ổn định: hoà thì SeenPro trước. */
final class PumpCodeHistoryMerger {
    private PumpCodeHistoryMerger() {}

    static List<PumpCodeHistory> mergePage(List<PumpCodeHistory> legacy, List<PumpCodeHistory> device,
                                           Comparator<PumpCodeHistory> order, int page, int size) {
        long from = (long) page * size;
        long to = from + size;
        var result = new ArrayList<PumpCodeHistory>(size);
        int i = 0, j = 0;
        for (long index = 0; index < to && (i < legacy.size() || j < device.size()); index++) {
            PumpCodeHistory next;
            if (j >= device.size() || (i < legacy.size() && order.compare(legacy.get(i), device.get(j)) <= 0)) {
                next = legacy.get(i++);
            } else {
                next = device.get(j++);
            }
            if (index >= from) result.add(next);
        }
        return result;
    }
}
