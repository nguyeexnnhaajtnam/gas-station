-- Đối soát lớp 4 (CLAUDE.md §7b): SEENGATE so Σ lít các giao dịch đã chốt với Δ đồng hồ tổng của trụ.
-- Thiết bị chỉ gửi biên bản khi LỆCH (MISMATCH) hoặc đồng hồ bị RESET; số cửa sổ khớp nằm trong heartbeat.
-- Lệch chưa xử lý -> cảnh báo RECON_MISMATCH. Không im lặng.
CREATE TABLE device_reconciliation (
    id             BIGSERIAL PRIMARY KEY,
    station_code   VARCHAR(16) NOT NULL REFERENCES device_credential(station_code),
    recon_id       VARCHAR(96) NOT NULL,
    dispenser      VARCHAR(8),
    status         VARCHAR(16) NOT NULL,            -- MISMATCH | RESET | OK | UNKNOWN
    meter_ml       BIGINT,                          -- Δ đồng hồ tổng
    recorded_ml    BIGINT,                          -- Σ lít các giao dịch thiết bị đã chốt trong cửa sổ
    diff_ml        BIGINT,                          -- meter - recorded; dương = nghi LỠ giao dịch
    sales          INTEGER,
    counter_delta  BIGINT,                          -- số lần bơm theo bộ đếm của trụ (null = không có)
    total_start    BIGINT,
    total_end      BIGINT,
    total_decimals SMALLINT,
    window_from    TIMESTAMPTZ,
    window_to      TIMESTAMPTZ,
    received_at    TIMESTAMPTZ NOT NULL DEFAULT CURRENT_TIMESTAMP,
    raw_payload    TEXT NOT NULL,
    resolved       BOOLEAN NOT NULL DEFAULT FALSE,
    CONSTRAINT device_reconciliation_uk UNIQUE (station_code, recon_id)
);
CREATE INDEX device_reconciliation_open_idx ON device_reconciliation (station_code)
    WHERE NOT resolved AND status <> 'OK';
