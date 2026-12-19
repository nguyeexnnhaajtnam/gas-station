package vn.gasstation.station.application;

import java.util.Optional;

/**
 * Quy đổi tham chiếu trạm người vận hành nhập (Station.id hoặc Station.code) về danh tính chuẩn.
 * Dùng khi gắn một thiết bị SEENGATE vào trạm.
 */
public interface StationReferenceResolver {

    /** Tra trên DANH SÁCH TRẠM THẬT của nguồn dữ liệu (có thể gọi nguồn). Kết quả Found luôn verified. */
    Lookup lookup(String idOrCode);

    /** Quy đổi offline theo định dạng, KHÔNG kiểm chứng (chỉ dùng khi người vận hành ép buộc). */
    Optional<StationIdentity> derive(String idOrCode);

    record StationIdentity(String id, String code, String name, boolean verified) {}

    sealed interface Lookup permits Found, NotFound, Unavailable {}
    /** Có trong danh sách trạm thật. */
    record Found(StationIdentity station) implements Lookup {}
    /** Đọc được danh sách nhưng không có trạm này. {@code stationsChecked} = số trạm đã đối chiếu. */
    record NotFound(int stationsChecked) implements Lookup {}
    /** Không đọc được danh sách (phiên SeenPro hết hạn, SeenPro lỗi...) -> chưa kết luận được. */
    record Unavailable(String reason) implements Lookup {}
}
