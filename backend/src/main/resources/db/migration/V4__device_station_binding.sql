-- Gắn thiết bị SEENGATE vào danh tính trạm SeenPro để định tuyến giao dịch vào màn hình theo trạm.
-- station_ref (đã có từ V2) = Station.id (UUID tất định từ tài khoản trạm SeenPro).
ALTER TABLE device_credential
    ADD COLUMN station_ref_code     VARCHAR(64),   -- Station.code = tài khoản trạm SeenPro (để người đọc nhận ra)
    ADD COLUMN station_ref_verified BOOLEAN NOT NULL DEFAULT FALSE;  -- đã đối chiếu với danh sách trạm thật chưa

CREATE INDEX device_credential_station_ref_idx ON device_credential (station_ref) WHERE station_ref IS NOT NULL;
