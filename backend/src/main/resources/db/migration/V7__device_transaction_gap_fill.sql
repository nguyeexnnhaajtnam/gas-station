-- Giao dịch BÙ (firmware 0.7.0, CLAUDE.md §14 mục 12/14.13): thiết bị phát hiện thiếu lít ngay sau một lần
-- chốt (';' làm mất số, hoặc lệch đồng hồ tổng lúc khởi động) tự dựng 1 giao dịch bù gửi tới CÙNG endpoint
-- /api/v1/ingest/transaction (gapFill:true + gapReason + gapMeta tuỳ chọn), KHÔNG phải một loại bản ghi riêng.
ALTER TABLE device_transaction
    ADD COLUMN gap_fill        BOOLEAN NOT NULL DEFAULT FALSE,
    ADD COLUMN gap_reason      VARCHAR(16),        -- "immediate" | "boot" | ... (do thiết bị tự đặt, không whitelist cứng)
    ADD COLUMN gap_meta_amount NUMERIC(14, 2),      -- ảnh chụp lần đọc "đang bơm" cuối trước khi mất số, nếu có
    ADD COLUMN gap_meta_volume NUMERIC(12, 3);

-- Lọc nhanh "các giao dịch bù gần đây" (cảnh báo Telegram, màn hình vận hành) mà không quét toàn bảng.
CREATE INDEX device_transaction_gap_fill_idx ON device_transaction (station_code, received_at DESC)
    WHERE gap_fill;
