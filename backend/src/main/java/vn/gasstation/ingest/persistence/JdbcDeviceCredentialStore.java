package vn.gasstation.ingest.persistence;

import org.springframework.jdbc.core.RowMapper;
import org.springframework.jdbc.core.simple.JdbcClient;
import org.springframework.stereotype.Repository;
import vn.gasstation.ingest.application.DeviceCredentialStore;
import vn.gasstation.ingest.domain.DeviceCredential;
import vn.gasstation.ingest.domain.DeviceStatus;
import vn.gasstation.ingest.domain.StationBinding;

import java.time.OffsetDateTime;
import java.util.List;
import java.util.Optional;

@Repository
public class JdbcDeviceCredentialStore implements DeviceCredentialStore {
    private static final RowMapper<DeviceStatus> STATUS = (rs, i) -> new DeviceStatus(
        rs.getString("station_code"), rs.getString("station_ref"), rs.getString("station_ref_code"),
        rs.getBoolean("station_ref_verified"), rs.getBoolean("enabled"),
        rs.getObject("last_seen_at", OffsetDateTime.class), rs.getObject("last_heartbeat_at", OffsetDateTime.class),
        rs.getString("firmware_version"), (Integer) rs.getObject("device_queue_count"),
        (Integer) rs.getObject("device_bad_count"), rs.getLong("server_quarantine_count"),
        rs.getLong("recon_quarantine_count"), rs.getLong("recon_missing"), rs.getLong("recon_excess"),
        rs.getLong("recon_review"), DeviceStatus.parseLastHttp(rs.getString("last_heartbeat")));

    private final JdbcClient jdbc;

    public JdbcDeviceCredentialStore(JdbcClient jdbc) { this.jdbc = jdbc; }

    @Override
    public Optional<DeviceCredential> find(String stationCode) {
        return jdbc.sql("SELECT station_code, api_key_hash, station_ref, enabled FROM device_credential WHERE station_code = ?")
            .param(stationCode).query(DeviceCredential.class).optional();
    }

    @Override
    public void save(DeviceCredential c) {
        jdbc.sql("""
                INSERT INTO device_credential (station_code, api_key_hash, station_ref, enabled)
                VALUES (?, ?, ?, ?)
                ON CONFLICT (station_code) DO UPDATE SET api_key_hash = EXCLUDED.api_key_hash,
                    station_ref = COALESCE(EXCLUDED.station_ref, device_credential.station_ref),
                    enabled = EXCLUDED.enabled, updated_at = CURRENT_TIMESTAMP
                """)
            .params(c.stationCode(), c.apiKeyHash(), c.stationRef(), c.enabled()).update();
    }

    @Override
    public boolean bindStation(StationBinding b) {
        return jdbc.sql("""
                UPDATE device_credential SET station_ref = ?, station_ref_code = ?, station_ref_verified = ?,
                    updated_at = CURRENT_TIMESTAMP
                WHERE station_code = ?
                """)
            .params(b.stationRef(), b.stationRefCode(), b.verified(), b.stationCode()).update() == 1;
    }

    @Override
    public void touch(String stationCode) {
        jdbc.sql("UPDATE device_credential SET last_seen_at = CURRENT_TIMESTAMP WHERE station_code = ?")
            .param(stationCode).update();
    }

    @Override
    public void recordHeartbeat(String stationCode, String firmwareVersion, Integer queued, Integer bad, String raw) {
        jdbc.sql("""
                UPDATE device_credential SET last_seen_at = CURRENT_TIMESTAMP, last_heartbeat_at = CURRENT_TIMESTAMP,
                    last_heartbeat = ?, firmware_version = ?, device_queue_count = ?, device_bad_count = ?
                WHERE station_code = ?
                """)
            .params(raw, firmwareVersion, queued, bad, stationCode).update();
    }

    @Override
    public List<DeviceStatus> statuses() {
        return jdbc.sql("""
                SELECT c.station_code, c.station_ref, c.station_ref_code, c.station_ref_verified, c.enabled, c.last_seen_at, c.last_heartbeat_at,
                       c.firmware_version, c.device_queue_count, c.device_bad_count, c.last_heartbeat,
                       (SELECT count(*) FROM device_ingest_quarantine q
                         WHERE q.station_code = c.station_code AND NOT q.resolved) AS server_quarantine_count,
                       (SELECT count(*) FROM device_ingest_quarantine q
                         WHERE q.station_code = c.station_code AND NOT q.resolved
                           AND q.reason LIKE 'reconciliation:%') AS recon_quarantine_count,
                       (SELECT count(*) FILTER (WHERE r.category = 'MISSING') FROM device_reconciliation r
                         WHERE r.station_code = c.station_code AND NOT r.resolved) AS recon_missing,
                       (SELECT count(*) FILTER (WHERE r.category = 'EXCESS') FROM device_reconciliation r
                         WHERE r.station_code = c.station_code AND NOT r.resolved) AS recon_excess,
                       (SELECT count(*) FILTER (WHERE r.category = 'REVIEW') FROM device_reconciliation r
                         WHERE r.station_code = c.station_code AND NOT r.resolved) AS recon_review
                FROM device_credential c ORDER BY c.station_code
                """)
            .query(STATUS).list();
    }
}
