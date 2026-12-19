package vn.gasstation.ingest.application;

/** Kênh đẩy cảnh báo thiết bị ra ngoài (Telegram...). Lỗi gửi KHÔNG được ném ra: cảnh báo vẫn còn trong log. */
public interface AlertChannel {
    /** @return true nếu đã gửi được */
    boolean send(String text);
}
