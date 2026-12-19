package vn.gasstation.ingest.persistence;

import org.slf4j.Logger;
import org.slf4j.LoggerFactory;
import org.springframework.jdbc.core.RowMapper;
import org.springframework.jdbc.core.simple.JdbcClient;
import org.springframework.stereotype.Repository;
import vn.gasstation.pumpcode.application.DevicePumpCodeHistorySource;
import vn.gasstation.pumpcode.application.PumpCodeHistoryOrder;
import vn.gasstation.pumpcode.application.PumpCodeHistorySearchRequest;
import vn.gasstation.pumpcode.domain.HistorySource;
import vn.gasstation.pumpcode.domain.InvoiceStatus;
import vn.gasstation.pumpcode.domain.PumpCodeHistory;

import java.math.BigDecimal;
import java.time.OffsetDateTime;
import java.time.ZoneOffset;
import java.util.ArrayList;
import java.util.List;
import java.util.Optional;
import java.util.regex.Pattern;

/**
 * Giao dịch SEENGATE của một trạm (device_credential.station_ref = Station.id), cùng bộ lọc với màn hình lịch sử mã bơm.
 *
 * <p>Mốc thời gian dùng để lọc/sắp xếp/hiển thị = finished_at (đồng hồ thiết bị) nếu hợp lý, ngược lại received_at
 * (đồng hồ server) — RTC chưa đặt giờ không làm giao dịch biến khỏi màn hình "hôm nay".
 *
 * <p>Thiết bị không có khách hàng/hoá đơn: lọc theo khách hàng hoặc "Đã xuất" -> không có dòng thiết bị nào.
 */
@Repository
public class JdbcDevicePumpCodeHistorySource implements DevicePumpCodeHistorySource {
    private static final Logger log = LoggerFactory.getLogger(JdbcDevicePumpCodeHistorySource.class);
    private static final ZoneOffset VIETNAM = ZoneOffset.ofHours(7);
    private static final Pattern NUMBER_FILTER = Pattern.compile("^\\s*(>=|<=|>|<|=)?\\s*([0-9]+(?:[.,][0-9]+)?)\\s*$");

    static final String EFFECTIVE_AT = """
        CASE WHEN t.finished_at IS NULL
                  OR t.finished_at < TIMESTAMPTZ '2020-01-01 00:00:00+07'
                  OR t.finished_at > t.received_at + INTERVAL '1 day'
             THEN t.received_at ELSE t.finished_at END""";

    private static final RowMapper<PumpCodeHistory> MAPPER = (rs, i) -> new PumpCodeHistory(
        rs.getString("pump_code"), rs.getString("dispenser"), rs.getString("fuel_type"),
        rs.getBigDecimal("unit_price"), rs.getBigDecimal("volume"), rs.getBigDecimal("amount"),
        rs.getObject("effective_at", OffsetDateTime.class).withOffsetSameInstant(VIETNAM),
        null, InvoiceStatus.NOT_ISSUED, null, HistorySource.DEVICE);

    private final JdbcClient jdbc;

    public JdbcDevicePumpCodeHistorySource(JdbcClient jdbc) { this.jdbc = jdbc; }

    @Override
    public long count(String stationId, PumpCodeHistorySearchRequest request) {
        var where = where(stationId, request);
        if (where.isEmpty()) return 0;
        var spec = jdbc.sql("SELECT count(*) FROM device_transaction t JOIN device_credential c "
            + "ON c.station_code = t.station_code WHERE " + where.get().sql);
        for (Object p : where.get().params) spec = spec.param(p);
        return spec.query(Long.class).single();
    }

    @Override
    public List<PumpCodeHistory> find(String stationId, PumpCodeHistorySearchRequest request, long offset, int limit) {
        var where = where(stationId, request);
        if (where.isEmpty() || limit <= 0) return List.of();
        String orderBy = switch (PumpCodeHistoryOrder.parse(request.sort())) {
            case NEWEST -> "effective_at DESC, t.id DESC";
            case OLDEST -> "effective_at ASC, t.id ASC";
            case AMOUNT_DESC -> "t.amount DESC, effective_at DESC, t.id DESC";
        };
        var spec = jdbc.sql("SELECT t.pump_code, t.dispenser, t.fuel_type, t.unit_price, t.volume, t.amount, "
            + EFFECTIVE_AT + " AS effective_at FROM device_transaction t JOIN device_credential c "
            + "ON c.station_code = t.station_code WHERE " + where.get().sql
            + " ORDER BY " + orderBy + " LIMIT ? OFFSET ?");
        for (Object p : where.get().params) spec = spec.param(p);
        return spec.param(limit).param(offset).query(MAPPER).list();
    }

    private record Where(String sql, List<Object> params) {}

    /** Empty = bộ lọc chắc chắn không khớp dòng thiết bị nào (khỏi chạy SQL). */
    private Optional<Where> where(String stationId, PumpCodeHistorySearchRequest r) {
        if (stationId == null || stationId.isBlank()) return Optional.empty();
        if (notBlank(r.customer())) return Optional.empty();                    // thiết bị không có khách hàng
        if ("ISSUED".equalsIgnoreCase(trim(r.status()))) return Optional.empty(); // thiết bị chưa xuất hoá đơn

        var sql = new StringBuilder("c.station_ref = ?");
        var params = new ArrayList<Object>();
        params.add(stationId);
        String localDate = "((" + EFFECTIVE_AT + ") AT TIME ZONE 'Asia/Ho_Chi_Minh')::date";
        if (r.from() != null) { sql.append(" AND ").append(localDate).append(" >= ?"); params.add(r.from()); }
        if (r.to() != null) { sql.append(" AND ").append(localDate).append(" <= ?"); params.add(r.to()); }
        if (notBlank(r.pumpId())) {
            sql.append(" AND ltrim(t.dispenser, '0') = ltrim(?, '0')");
            params.add(trim(r.pumpId()));
        }
        if (notBlank(r.fuelType())) {
            sql.append(" AND lower(t.fuel_type) = lower(?)");
            params.add(trim(r.fuelType()));
        }
        if (!numberFilter("t.amount", r.amountFilter(), sql, params)) return Optional.empty();
        if (!numberFilter("t.volume", r.volumeFilter(), sql, params)) return Optional.empty();
        return Optional.of(new Where(sql.toString(), params));
    }

    /** Hỗ trợ "120000", ">=100000", "<5,5"... Cú pháp khác: không áp được cho thiết bị -> bỏ dòng thiết bị (log). */
    private static boolean numberFilter(String column, String filter, StringBuilder sql, List<Object> params) {
        if (!notBlank(filter)) return true;
        var m = NUMBER_FILTER.matcher(filter);
        if (!m.matches()) {
            log.info("event=pump-code.device.filter_unsupported column={} filter=\"{}\" - device rows excluded", column, filter);
            return false;
        }
        String op = m.group(1) == null ? "=" : m.group(1);
        sql.append(" AND ").append(column).append(' ').append(op).append(" ?");
        params.add(new BigDecimal(m.group(2).replace(',', '.')));
        return true;
    }

    private static boolean notBlank(String s) { return s != null && !s.isBlank(); }
    private static String trim(String s) { return s == null ? null : s.trim(); }
}
