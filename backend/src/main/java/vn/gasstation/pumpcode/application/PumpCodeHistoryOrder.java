package vn.gasstation.pumpcode.application;

import vn.gasstation.pumpcode.domain.PumpCodeHistory;

import java.math.BigDecimal;
import java.time.OffsetDateTime;
import java.util.Comparator;

/** Các kiểu sắp xếp màn hình hỗ trợ ("finishedAt,desc" | "finishedAt,asc" | "amount,desc"). Mặc định mới nhất trước. */
public enum PumpCodeHistoryOrder {
    NEWEST, OLDEST, AMOUNT_DESC;

    public static PumpCodeHistoryOrder parse(String sort) {
        if (sort == null) return NEWEST;
        return switch (sort.replace(" ", "").toLowerCase()) {
            case "finishedat,asc" -> OLDEST;
            case "amount,desc" -> AMOUNT_DESC;
            default -> NEWEST;
        };
    }

    public Comparator<PumpCodeHistory> comparator() {
        Comparator<PumpCodeHistory> byTimeAsc = Comparator.comparing(PumpCodeHistory::finishedAt,
            Comparator.nullsFirst(Comparator.<OffsetDateTime>naturalOrder()));
        return switch (this) {
            case NEWEST -> byTimeAsc.reversed();
            case OLDEST -> byTimeAsc;
            case AMOUNT_DESC -> Comparator.comparing(PumpCodeHistory::amount,
                    Comparator.nullsFirst(Comparator.<BigDecimal>naturalOrder())).reversed()
                .thenComparing(byTimeAsc.reversed());
        };
    }
}
