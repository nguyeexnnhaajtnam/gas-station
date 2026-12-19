package vn.gasstation.ingest.domain;

import java.time.OffsetDateTime;

/** Payload đã xác thực nhưng không chuẩn hoá được; {@code payload} là bản giải mã UTF-8 (lỗi -> U+FFFD) để đọc. */
public record QuarantinedPayload(long id, String stationCode, OffsetDateTime receivedAt, String reason,
                                 String payload, boolean resolved) {}
