-- Device ingest: SEENGATE masters push completed pump transactions directly to this backend.

CREATE TABLE device_credential (
    station_code VARCHAR(16) PRIMARY KEY,           -- short code stored on the SD card (/HETHONG/DEVICE.TXT)
    api_key_hash CHAR(64) NOT NULL,                 -- SHA-256 hex of the device API key
    station_ref  VARCHAR(64),                       -- optional link to Station.id (SeenPro UUID) when known
    enabled      BOOLEAN NOT NULL DEFAULT TRUE,
    created_at   TIMESTAMPTZ NOT NULL DEFAULT CURRENT_TIMESTAMP,
    updated_at   TIMESTAMPTZ NOT NULL DEFAULT CURRENT_TIMESTAMP,
    CONSTRAINT device_credential_code_format CHECK (station_code ~ '^[A-Za-z0-9_]{1,16}$')
);

CREATE TABLE device_transaction (
    id           BIGSERIAL PRIMARY KEY,
    device_tx_id VARCHAR(64) NOT NULL,
    station_code VARCHAR(16) NOT NULL REFERENCES device_credential(station_code),
    dispenser    VARCHAR(8)  NOT NULL,
    pump_code    VARCHAR(20) NOT NULL,
    fuel_type    VARCHAR(64),
    unit_price   NUMERIC(12, 2) NOT NULL,
    volume       NUMERIC(12, 3) NOT NULL,
    amount       NUMERIC(14, 2) NOT NULL,
    finished_at  TIMESTAMPTZ,                       -- device clock (RTC); may be wrong
    received_at  TIMESTAMPTZ NOT NULL DEFAULT CURRENT_TIMESTAMP -- server clock, authoritative fallback
);

CREATE UNIQUE INDEX device_transaction_tx_id_uq ON device_transaction (device_tx_id);
CREATE INDEX device_transaction_station_time_idx ON device_transaction (station_code, received_at DESC);
