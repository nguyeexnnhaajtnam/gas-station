-- Review lớp 4 (CLAUDE.md §7b, 2026-12-05):
--  * giữ DẤU độ lệch: category MISSING (ghi < đồng hồ = THIẾU data, gấp) tách khỏi EXCESS (đếm dư);
--  * khoá biên bản theo windowIndex (bền qua reboot) + cờ afterReboot (DOWNTIME_GAP) / forced (đóng lúc đang bơm);
--  * đánh dấu đã xử lý qua API thay vì UPDATE tay.
ALTER TABLE device_reconciliation
    ADD COLUMN category      VARCHAR(16),        -- OK | MISSING | EXCESS | REVIEW (RESET, không rõ)
    ADD COLUMN window_index  BIGINT,
    ADD COLUMN after_reboot  BOOLEAN,
    ADD COLUMN forced        BOOLEAN,
    ADD COLUMN resolved_at   TIMESTAMPTZ,
    ADD COLUMN resolved_by   VARCHAR(100),
    ADD COLUMN resolved_note TEXT;

-- Biên bản firmware 0.3.0 (status MISMATCH, chưa tách hướng): suy hướng từ dấu diff_ml.
UPDATE device_reconciliation SET category = CASE
    WHEN status = 'OK' THEN 'OK'
    WHEN status IN ('MISSING', 'DOWNTIME_GAP') OR (status = 'MISMATCH' AND diff_ml > 0) THEN 'MISSING'
    WHEN status = 'EXCESS' OR (status = 'MISMATCH' AND diff_ml < 0) THEN 'EXCESS'
    ELSE 'REVIEW' END;
ALTER TABLE device_reconciliation ALTER COLUMN category SET NOT NULL;

DROP INDEX IF EXISTS device_reconciliation_open_idx;
CREATE INDEX device_reconciliation_open_idx ON device_reconciliation (station_code, category)
    WHERE NOT resolved AND category <> 'OK';

ALTER TABLE device_ingest_quarantine
    ADD COLUMN resolved_at   TIMESTAMPTZ,
    ADD COLUMN resolved_by   VARCHAR(100),
    ADD COLUMN resolved_note TEXT;
