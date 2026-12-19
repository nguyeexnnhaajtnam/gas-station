package vn.gasstation.ingest.application;

/** Mọi kết quả đều trả HTTP 200: thiết bị được phép xoá khỏi hàng đợi vì dữ liệu đã nằm an toàn trên server. */
public enum IngestResult {
    STORED,       // lưu thành giao dịch
    DUPLICATE,    // deviceTxId đã có
    QUARANTINED   // không chuẩn hoá được -> lưu nguyên byte vào device_ingest_quarantine
}
