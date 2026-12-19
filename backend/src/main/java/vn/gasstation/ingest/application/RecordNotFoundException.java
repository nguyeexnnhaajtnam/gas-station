package vn.gasstation.ingest.application;

/** Biên bản đối soát / payload cách ly không tồn tại (hoặc không thuộc thiết bị này). */
public class RecordNotFoundException extends RuntimeException {
    public RecordNotFoundException(String what, String stationCode, long id) {
        super(what + " " + id + " not found for device " + stationCode);
    }
}
