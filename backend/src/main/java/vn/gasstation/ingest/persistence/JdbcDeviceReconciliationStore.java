package vn.gasstation.ingest.persistence;

import org.springframework.jdbc.core.simple.JdbcClient;
import org.springframework.stereotype.Repository;
import vn.gasstation.ingest.application.DeviceReconciliationStore;
import vn.gasstation.ingest.domain.DeviceReconciliation;
import vn.gasstation.ingest.domain.ReconCategory;

import java.sql.ResultSet;
import java.sql.SQLException;
import java.time.OffsetDateTime;
import java.util.List;

@Repository
public class JdbcDeviceReconciliationStore implements DeviceReconciliationStore {
    private final JdbcClient jdbc;

    public JdbcDeviceReconciliationStore(JdbcClient jdbc) { this.jdbc = jdbc; }

    @Override
    public boolean insertIfAbsent(DeviceReconciliation r, String raw) {
        return jdbc.sql("""
                INSERT INTO device_reconciliation (station_code, recon_id, dispenser, status, category, window_index,
                    after_reboot, forced, meter_ml, recorded_ml, diff_ml, sales, counter_delta, total_start, total_end,
                    total_decimals, window_from, window_to, raw_payload)
                VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)
                ON CONFLICT (station_code, recon_id) DO NOTHING
                """)
            .params(r.stationCode(), r.reconId(), r.dispenser(), r.status(), r.category().name(), r.windowIndex(),
                r.afterReboot(), r.forced(), r.meterMl(), r.recordedMl(), r.diffMl(), r.sales(), r.counterDelta(),
                r.totalStart(), r.totalEnd(), r.totalDecimals(), r.windowFrom(), r.windowTo(), raw)
            .update() == 1;
    }

    @Override
    public List<DeviceReconciliation> list(String stationCode, int limit) {
        return jdbc.sql("SELECT * FROM device_reconciliation WHERE station_code = ? ORDER BY id DESC LIMIT ?")
            .params(stationCode, limit)
            .query((rs, i) -> map(rs)).list();
    }

    @Override
    public boolean resolve(String stationCode, long id, String by, String note) {
        return jdbc.sql("""
                UPDATE device_reconciliation SET resolved = TRUE, resolved_at = CURRENT_TIMESTAMP, resolved_by = ?,
                    resolved_note = ?
                WHERE station_code = ? AND id = ?
                """)
            .params(by, note, stationCode, id).update() == 1;
    }

    private static DeviceReconciliation map(ResultSet rs) throws SQLException {
        return new DeviceReconciliation(rs.getLong("id"), rs.getString("station_code"), rs.getString("recon_id"),
            rs.getString("dispenser"), rs.getString("status"), ReconCategory.valueOf(rs.getString("category")),
            (Long) rs.getObject("window_index"), (Boolean) rs.getObject("after_reboot"), (Boolean) rs.getObject("forced"),
            (Long) rs.getObject("meter_ml"), (Long) rs.getObject("recorded_ml"), (Long) rs.getObject("diff_ml"),
            (Integer) rs.getObject("sales"), (Long) rs.getObject("counter_delta"), (Long) rs.getObject("total_start"),
            (Long) rs.getObject("total_end"),
            rs.getObject("total_decimals") == null ? null : rs.getInt("total_decimals"),
            rs.getObject("window_from", OffsetDateTime.class), rs.getObject("window_to", OffsetDateTime.class),
            rs.getObject("received_at", OffsetDateTime.class), rs.getBoolean("resolved"),
            rs.getObject("resolved_at", OffsetDateTime.class), rs.getString("resolved_by"), rs.getString("resolved_note"));
    }
}
