package vn.gasstation.ingest.persistence;

import org.springframework.jdbc.core.RowMapper;
import org.springframework.jdbc.core.simple.JdbcClient;
import org.springframework.stereotype.Repository;
import vn.gasstation.ingest.application.DeviceTransactionStore;
import vn.gasstation.ingest.domain.DeviceTransaction;

import java.time.OffsetDateTime;
import java.util.List;
import java.util.Optional;

@Repository
public class JdbcDeviceTransactionStore implements DeviceTransactionStore {
    private static final String COLUMNS = "device_tx_id, station_code, dispenser, pump_code, fuel_type, "
        + "unit_price, volume, amount, finished_at, received_at, gap_fill, gap_reason, gap_meta_amount, gap_meta_volume";
    private static final RowMapper<DeviceTransaction> MAPPER = (rs, i) -> new DeviceTransaction(
        rs.getString("device_tx_id"), rs.getString("station_code"), rs.getString("dispenser"),
        rs.getString("pump_code"), rs.getString("fuel_type"), rs.getBigDecimal("unit_price"),
        rs.getBigDecimal("volume"), rs.getBigDecimal("amount"),
        rs.getObject("finished_at", OffsetDateTime.class),
        rs.getObject("received_at", OffsetDateTime.class).toInstant(),
        rs.getBoolean("gap_fill"), rs.getString("gap_reason"),
        rs.getBigDecimal("gap_meta_amount"), rs.getBigDecimal("gap_meta_volume"));

    private final JdbcClient jdbc;

    public JdbcDeviceTransactionStore(JdbcClient jdbc) { this.jdbc = jdbc; }

    @Override
    public boolean insertIfAbsent(DeviceTransaction t, String normalizationNotes, byte[] rawPayload) {
        return jdbc.sql("""
                INSERT INTO device_transaction (device_tx_id, station_code, dispenser, pump_code, fuel_type,
                    unit_price, volume, amount, finished_at, normalization_notes, raw_payload,
                    gap_fill, gap_reason, gap_meta_amount, gap_meta_volume)
                VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)
                ON CONFLICT (device_tx_id) DO NOTHING
                """)
            .params(t.deviceTxId(), t.stationCode(), t.dispenser(), t.pumpCode(), t.fuelType(),
                t.unitPrice(), t.volume(), t.amount(), t.finishedAt(), normalizationNotes, rawPayload,
                t.gapFill(), t.gapReason(), t.gapMetaAmount(), t.gapMetaVolume())
            .update() == 1;
    }

    @Override
    public Optional<DeviceTransaction> find(String deviceTxId) {
        return jdbc.sql("SELECT " + COLUMNS + " FROM device_transaction WHERE device_tx_id = ?")
            .param(deviceTxId).query(MAPPER).optional();
    }

    @Override
    public List<DeviceTransaction> recent(String stationCode, int limit) {
        return jdbc.sql("SELECT " + COLUMNS + " FROM device_transaction WHERE station_code = ? "
                + "ORDER BY received_at DESC LIMIT ?")
            .params(stationCode, limit).query(MAPPER).list();
    }
}
