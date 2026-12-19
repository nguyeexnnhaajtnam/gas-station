package vn.gasstation.ingest.application;

import vn.gasstation.ingest.domain.QuarantinedPayload;
import java.util.List;

public interface IngestQuarantineStore {
    long save(String stationCode, String reason, byte[] rawPayload);
    List<QuarantinedPayload> list(String stationCode, int limit);
    /** @return false nếu không có payload id này của thiết bị này. */
    boolean resolve(String stationCode, long id, String by, String note);
}
