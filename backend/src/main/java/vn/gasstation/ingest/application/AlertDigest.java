package vn.gasstation.ingest.application;

import java.time.Duration;
import java.time.Instant;
import java.util.ArrayList;
import java.util.HashMap;
import java.util.HashSet;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.Optional;
import java.util.Set;

/**
 * Lọc trùng + giới hạn tần suất cảnh báo thiết bị trước khi đẩy ra kênh ngoài (Telegram).
 *
 * <p>Mỗi lần kiểm tra trả TỐI ĐA MỘT tin nhắn gộp mọi trạm (= giới hạn tần suất tự nhiên: 1 tin / chu kỳ).
 * Một trạm có mặt trong tin khi:
 * <ul>
 *   <li>xuất hiện loại cảnh báo MỚI (vd OFFLINE), hoặc số đếm TĂNG (RECON_MISSING:1 -> 2 = thêm một lần thiếu);</li>
 *   <li>vẫn còn cảnh báo sau {@code remindInterval} kể từ lần báo trước (nhắc lại, không im lặng);</li>
 *   <li>hết sạch cảnh báo sau khi đã từng báo (báo "đã ổn" một lần).</li>
 * </ul>
 * Số đếm giảm hoặc giữ nguyên -> không báo. Trạng thái nằm trong RAM: backend khởi động lại thì cảnh báo đang mở
 * được báo lại một lần — chấp nhận được, thà lặp còn hơn sót.
 */
public class AlertDigest {
    public record Entry(String stationCode, List<String> alerts) {}

    private record Sent(Map<String, Long> counts, Instant at) {}

    private final Set<String> types;
    private final Duration remindInterval;
    private Map<String, Sent> sent = new HashMap<>();
    private Map<String, Sent> pending;   // trạng thái sau khi tin nhắn vừa trả về được gửi THÀNH CÔNG

    /** @param types loại cảnh báo được đẩy ra ngoài (phần trước dấu ':'); rỗng = mọi loại */
    public AlertDigest(Set<String> types, Duration remindInterval) {
        this.types = Set.copyOf(types);
        this.remindInterval = remindInterval;
    }

    /**
     * Tin nhắn cần gửi (nếu có). Gửi được thì gọi {@link #confirmSent()}; gửi lỗi thì KHÔNG gọi -> lần kiểm tra sau
     * tính lại từ trạng thái cũ và báo lại (cảnh báo không bị nuốt vì Telegram lỗi).
     */
    public synchronized Optional<String> evaluate(Instant now, List<Entry> current) {
        Map<String, Sent> sent = new HashMap<>(this.sent);
        var lines = new ArrayList<String>();
        var seen = new HashSet<String>();
        for (Entry e : current) {
            seen.add(e.stationCode());
            Map<String, Long> counts = relevant(e.alerts());
            Sent prev = sent.get(e.stationCode());
            if (counts.isEmpty()) {
                if (prev != null) {
                    lines.add("✅ " + e.stationCode() + ": hết cảnh báo");
                    sent.remove(e.stationCode());
                }
                continue;
            }
            var news = new ArrayList<String>();
            counts.forEach((type, n) -> {
                Long before = prev == null ? null : prev.counts().get(type);
                if (before == null) news.add(label(type, n) + " (mới)");
                else if (isCode(type)) { if (n.longValue() != before) news.add(label(type, n) + " (trước: " + before + ")"); }
                else if (n > before) news.add(label(type, n) + " (tăng từ " + before + ")");
            });
            boolean remind = prev != null && news.isEmpty()
                && Duration.between(prev.at(), now).compareTo(remindInterval) >= 0;
            if (!news.isEmpty()) {
                var rest = new ArrayList<String>();
                counts.forEach((type, n) -> {
                    Long before = prev == null ? null : prev.counts().get(type);
                    if (before != null && n <= before && !(isCode(type) && n.longValue() != before)) rest.add(label(type, n));
                });
                lines.add("⚠️ " + e.stationCode() + ": " + String.join("; ", news)
                    + (rest.isEmpty() ? "" : " | còn: " + String.join("; ", rest)));
                sent.put(e.stationCode(), new Sent(counts, now));
            } else if (remind) {
                lines.add("🔁 " + e.stationCode() + ": vẫn còn — " + String.join("; ",
                    counts.entrySet().stream().map(x -> label(x.getKey(), x.getValue())).toList()));
                sent.put(e.stationCode(), new Sent(counts, now));
            } else if (prev != null) {
                // Giữ mốc lần báo trước, cập nhật số: đã xử lý 1 biên bản (2 -> 1) rồi có biên bản mới (-> 2) vẫn được báo.
                sent.put(e.stationCode(), new Sent(counts, prev.at()));
            }
        }
        // Thiết bị bị xoá / tắt khỏi danh sách: quên đi, không báo.
        sent.keySet().removeIf(code -> !seen.contains(code));
        if (lines.isEmpty()) {
            this.sent = sent;     // chỉ cập nhật số / dọn thiết bị đã xoá: không có gì phải gửi
            this.pending = null;
            return Optional.empty();
        }
        this.pending = sent;
        return Optional.of("SEENGATE — cảnh báo thiết bị\n" + String.join("\n", lines));
    }

    /** Tin nhắn vừa lấy từ {@link #evaluate} đã gửi thành công. */
    public synchronized void confirmSent() {
        if (pending != null) sent = pending;
        pending = null;
    }

    private Map<String, Long> relevant(List<String> alerts) {
        var out = new LinkedHashMap<String, Long>();
        for (String a : alerts) {
            int colon = a.indexOf(':');
            String type = colon < 0 ? a : a.substring(0, colon);
            if (!types.isEmpty() && !types.contains(type)) continue;
            long n = 1;
            if (colon >= 0) {
                try { n = Long.parseLong(a.substring(colon + 1)); } catch (NumberFormatException ignored) { n = 1; }
            }
            out.put(type, n);
        }
        return out;
    }

    /** Số sau ':' là MÃ (không phải số đếm): đổi mã nào cũng là chuyện mới. */
    private static boolean isCode(String type) { return "LAST_HTTP".equals(type); }

    static String label(String type, long n) {
        return switch (type) {
            case "OFFLINE" -> "mất liên lạc (>15 phút không heartbeat)";
            case "BACKLOG" -> "hàng đợi dồn " + n + " giao dịch";
            case "DEVICE_BADQ" -> n + " giao dịch kẹt trong /BAD";
            case "LAST_HTTP" -> "lần gửi gần nhất lỗi HTTP " + n;
            case "RECON_MISSING" -> n + " biên bản THIẾU (nghi mất giao dịch)";
            case "RECON_EXCESS" -> n + " biên bản DƯ";
            case "RECON_REVIEW" -> n + " biên bản cần xem (reset/mất điện)";
            case "RECON_QUARANTINE" -> n + " biên bản đối soát hỏng";
            case "SERVER_QUARANTINE" -> n + " payload bị cách ly";
            default -> n == 1 ? type : type + ":" + n;
        };
    }
}
