package vn.gasstation.ingest.persistence;

import org.springframework.jdbc.core.simple.JdbcClient;
import org.springframework.stereotype.Repository;
import vn.gasstation.ingest.application.IngestQuarantineStore;
import vn.gasstation.ingest.domain.QuarantinedPayload;

import java.nio.charset.StandardCharsets;
import java.time.OffsetDateTime;
import java.util.List;

@Repository
public class JdbcIngestQuarantineStore implements IngestQuarantineStore {
    private final JdbcClient jdbc;

    public JdbcIngestQuarantineStore(JdbcClient jdbc) { this.jdbc = jdbc; }

    @Override
    public long save(String stationCode, String reason, byte[] rawPayload) {
        return jdbc.sql("INSERT INTO device_ingest_quarantine (station_code, reason, raw_payload) VALUES (?, ?, ?) RETURNING id")
            .params(stationCode, reason, rawPayload).query(Long.class).single();
    }

    @Override
    public boolean resolve(String stationCode, long id, String by, String note) {
        return jdbc.sql("""
                UPDATE device_ingest_quarantine SET resolved = TRUE, resolved_at = CURRENT_TIMESTAMP, resolved_by = ?,
                    resolved_note = ?
                WHERE station_code = ? AND id = ?
                """)
            .params(by, note, stationCode, id).update() == 1;
    }

    @Override
    public List<QuarantinedPayload> list(String stationCode, int limit) {
        return jdbc.sql("""
                SELECT id, station_code, received_at, reason, raw_payload, resolved FROM device_ingest_quarantine
                WHERE station_code = ? ORDER BY id DESC LIMIT ?
                """)
            .params(stationCode, limit)
            .query((rs, i) -> new QuarantinedPayload(rs.getLong("id"), rs.getString("station_code"),
                rs.getObject("received_at", OffsetDateTime.class), rs.getString("reason"),
                new String(rs.getBytes("raw_payload"), StandardCharsets.UTF_8), rs.getBoolean("resolved")))
            .list();
    }
}
