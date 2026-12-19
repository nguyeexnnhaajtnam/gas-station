-- Ingest "nhận + chuẩn hoá" thay vì trả 400; dữ liệu không cứu được thì cách ly trên server, không bao giờ mất.

-- Giao dịch đã được chuẩn hoá: ghi lại sửa gì + payload gốc (chỉ lưu khi có sửa).
ALTER TABLE device_transaction
    ADD COLUMN normalization_notes TEXT,
    ADD COLUMN raw_payload BYTEA;

-- Payload đã xác thực nhưng không thể thành giao dịch (JSON hỏng, thiếu tiền...). Lưu nguyên byte để xử lý tay.
CREATE TABLE device_ingest_quarantine (
    id          BIGSERIAL PRIMARY KEY,
    station_code VARCHAR(16) NOT NULL REFERENCES device_credential(station_code),
    received_at TIMESTAMPTZ NOT NULL DEFAULT CURRENT_TIMESTAMP,
    reason      TEXT NOT NULL,
    raw_payload BYTEA NOT NULL,
    resolved    BOOLEAN NOT NULL DEFAULT FALSE
);
CREATE INDEX device_ingest_quarantine_open_idx ON device_ingest_quarantine (station_code) WHERE NOT resolved;

-- Sức khoẻ thiết bị (heartbeat): để phát hiện /BAD trên thẻ SD, tồn đọng, mất kết nối.
ALTER TABLE device_credential
    ADD COLUMN last_seen_at       TIMESTAMPTZ,
    ADD COLUMN last_heartbeat_at  TIMESTAMPTZ,
    ADD COLUMN last_heartbeat     TEXT,
    ADD COLUMN firmware_version   VARCHAR(32),
    ADD COLUMN device_queue_count INTEGER,
    ADD COLUMN device_bad_count   INTEGER;
