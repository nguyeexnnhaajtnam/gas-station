package vn.gasstation.ingest.domain;

import java.time.Duration;
import java.time.Instant;
import java.time.OffsetDateTime;
import java.util.ArrayList;
import java.util.List;
import java.util.regex.Matcher;
import java.util.regex.Pattern;

/** Sức khoẻ một SEENGATE: heartbeat gần nhất + số payload bị cách ly trên server. */
public record DeviceStatus(String stationCode, String stationRef, String stationRefCode, boolean stationRefVerified,
                           boolean enabled, OffsetDateTime lastSeenAt,
                           OffsetDateTime lastHeartbeatAt, String firmwareVersion, Integer deviceQueueCount,
                           Integer deviceBadCount, long serverQuarantineCount, long reconQuarantineCount,
                           long reconMissing, long reconExcess, long reconReview, Integer lastHttp) {

    public DeviceStatus(String stationCode, String stationRef, String stationRefCode, boolean stationRefVerified,
                        boolean enabled, OffsetDateTime lastSeenAt, OffsetDateTime lastHeartbeatAt, String firmwareVersion,
                        Integer deviceQueueCount, Integer deviceBadCount, long serverQuarantineCount,
                        long reconQuarantineCount, long reconMissing, long reconExcess, long reconReview) {
        this(stationCode, stationRef, stationRefCode, stationRefVerified, enabled, lastSeenAt, lastHeartbeatAt,
            firmwareVersion, deviceQueueCount, deviceBadCount, serverQuarantineCount, reconQuarantineCount,
            reconMissing, reconExcess, reconReview, null);
    }

    private static final Pattern LAST_HTTP = Pattern.compile("\"lastHttp\"\\s*:\\s*(-?\\d{1,4})");

    /** Mã HTTP của lần gửi gần nhất trước heartbeat (firmware: -1 = chưa gửi, 0 = không kết nối được). */
    public static Integer parseLastHttp(String heartbeatJson) {
        if (heartbeatJson == null) return null;
        Matcher m = LAST_HTTP.matcher(heartbeatJson);
        return m.find() ? Integer.valueOf(m.group(1)) : null;
    }

    public static final Duration OFFLINE_AFTER = Duration.ofMinutes(15);   // heartbeat mỗi 5 phút
    public static final int BACKLOG_THRESHOLD = 100;

    /** Cảnh báo cần người xử lý. Rỗng = ổn. */
    public List<String> alerts(Instant now) {
        var alerts = new ArrayList<String>();
        if (!enabled) return alerts;
        if (deviceBadCount != null && deviceBadCount > 0) alerts.add("DEVICE_BADQ:" + deviceBadCount);
        if (serverQuarantineCount > 0) alerts.add("SERVER_QUARANTINE:" + serverQuarantineCount);
        // Đối soát giữ DẤU: THIẾU (đồng hồ > số đã ghi, nghi mất tiền) là gấp nhất, tách khỏi DƯ.
        if (reconMissing > 0) alerts.add("RECON_MISSING:" + reconMissing);
        if (reconExcess > 0) alerts.add("RECON_EXCESS:" + reconExcess);
        if (reconReview > 0) alerts.add("RECON_REVIEW:" + reconReview);
        if (reconQuarantineCount > 0) alerts.add("RECON_QUARANTINE:" + reconQuarantineCount);   // biên bản hỏng, không im lặng
        if (stationRef == null) alerts.add("NO_STATION_REF");   // giao dịch vẫn lưu nhưng không hiện ở màn hình trạm nào
        else if (!stationRefVerified) alerts.add("STATION_REF_UNVERIFIED");   // gắn bằng force, chưa khớp danh sách trạm thật
        // Server/relay trả 3xx/4xx/5xx cho lần gửi gần nhất (relay redirect sang HTTPS, sai key, backend lỗi...).
        // 0 (mất kết nối) là chuyện mạng thoáng qua -> đã có OFFLINE/BACKLOG lo, không báo ở đây.
        if (lastHttp != null && lastHttp >= 300) alerts.add("LAST_HTTP:" + lastHttp);
        if (deviceQueueCount != null && deviceQueueCount > BACKLOG_THRESHOLD) alerts.add("BACKLOG:" + deviceQueueCount);
        if (lastSeenAt == null) alerts.add("NEVER_SEEN");
        else if (Duration.between(lastSeenAt.toInstant(), now).compareTo(OFFLINE_AFTER) > 0) alerts.add("OFFLINE");
        return alerts;
    }
}
