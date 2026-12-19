package vn.gasstation.ingest.application;

/** Không kiểm chứng được station_ref với danh sách trạm thật. Gửi lại với force=true để vẫn gắn (verified=false). */
public class StationVerificationException extends RuntimeException {
    public enum Reason { NOT_FOUND, SOURCE_UNAVAILABLE }
    private final Reason reason;

    public StationVerificationException(Reason reason, String message) {
        super(message);
        this.reason = reason;
    }

    public Reason reason() { return reason; }
}
