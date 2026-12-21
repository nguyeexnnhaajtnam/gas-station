package vn.gasstation.ingest.application;

import com.fasterxml.jackson.databind.JsonNode;
import vn.gasstation.ingest.domain.DeviceTransaction;

import java.math.BigDecimal;
import java.math.RoundingMode;
import java.nio.charset.StandardCharsets;
import java.security.MessageDigest;
import java.security.NoSuchAlgorithmException;
import java.time.Instant;
import java.time.LocalDateTime;
import java.time.OffsetDateTime;
import java.time.ZoneOffset;
import java.time.format.DateTimeParseException;
import java.util.ArrayList;
import java.util.HexFormat;
import java.util.List;

/**
 * Biến payload của thiết bị thành giao dịch hợp lệ, ưu tiên NHẬN + SỬA thay vì từ chối.
 * Mọi chỗ đã sửa được ghi vào notes. Chỉ trả {@link Rejected} khi không thể có một giao dịch đúng nghĩa
 * (không có số tiền, không có danh tính giao dịch...) — khi đó service cách ly nguyên byte trên server.
 */
public final class DeviceTransactionNormalizer {
    static final int FUEL_MAX = 64, DISPENSER_MAX = 8, PUMP_CODE_MAX = 20, TX_ID_MAX = 64, GAP_REASON_MAX = 16;
    static final ZoneOffset VIETNAM = ZoneOffset.ofHours(7);
    // Giới hạn theo cột NUMERIC trong V2__device_ingest.sql
    static final BigDecimal MAX_AMOUNT = new BigDecimal("999999999999.99");
    static final BigDecimal MAX_VOLUME = new BigDecimal("999999999.999");
    static final BigDecimal MAX_PRICE = new BigDecimal("9999999999.99");
    static final OffsetDateTime EARLIEST_PLAUSIBLE = OffsetDateTime.of(2020, 1, 1, 0, 0, 0, 0, VIETNAM);

    public sealed interface Result permits Accepted, Rejected {}
    public record Accepted(DeviceTransaction transaction, List<String> notes) implements Result {}
    public record Rejected(String reason) implements Result {}

    public Result normalize(String station, JsonNode body, Instant now) {
        if (body == null || !body.isObject()) return new Rejected("body is not a JSON object");
        var notes = new ArrayList<String>();

        String bodyStation = text(body, "stationId");
        if (bodyStation == null) bodyStation = text(body, "stationCode");
        if (bodyStation != null && !bodyStation.equals(station)) {
            notes.add("body stationId '" + bodyStation + "' ignored, authenticated station used");
        }

        // --- Số liệu ---
        BigDecimal amount = number(body, "amount", notes);
        BigDecimal volume = number(body, "volume", notes);
        BigDecimal price = number(body, "unitPrice", notes);
        if (amount == null) return new Rejected("amount missing or not a number");
        if (amount.signum() < 0) return new Rejected("amount negative: " + amount.toPlainString());
        if (volume != null && volume.signum() < 0) return new Rejected("volume negative: " + volume.toPlainString());
        if (price != null && price.signum() < 0) {
            notes.add("negative unitPrice " + price.toPlainString() + " dropped");
            price = null;
        }
        if (volume == null) {
            if (price == null || price.signum() == 0) return new Rejected("volume missing and cannot be derived");
            volume = amount.divide(price, 3, RoundingMode.HALF_UP);
            notes.add("volume derived from amount/unitPrice");
        }
        if (price == null) {
            price = volume.signum() > 0 ? amount.divide(volume, 2, RoundingMode.HALF_UP) : BigDecimal.ZERO;
            notes.add("unitPrice derived from amount/volume");
        }
        amount = scale(amount, 2, "amount", notes);
        volume = scale(volume, 3, "volume", notes);
        price = scale(price, 2, "unitPrice", notes);
        if (amount.compareTo(MAX_AMOUNT) > 0) return new Rejected("amount out of range: " + amount.toPlainString());
        if (volume.compareTo(MAX_VOLUME) > 0) return new Rejected("volume out of range: " + volume.toPlainString());
        if (price.compareTo(MAX_PRICE) > 0) return new Rejected("unitPrice out of range: " + price.toPlainString());

        // --- Danh tính ---
        String dispenser = clean(text(body, "dispenser"));
        if (dispenser == null) {
            dispenser = "00";
            notes.add("dispenser missing -> 00");
        } else if (dispenser.matches("\\d")) {
            dispenser = "0" + dispenser;
            notes.add("dispenser padded to " + dispenser);
        }
        dispenser = truncate(dispenser, DISPENSER_MAX, "dispenser", notes);

        String txId = clean(text(body, "deviceTxId"));
        String pumpCode = clean(text(body, "pumpCode"));
        if (pumpCode == null && txId != null) {
            pumpCode = txId.substring(txId.lastIndexOf('-') + 1);
            notes.add("pumpCode taken from deviceTxId");
        }
        if (pumpCode == null || pumpCode.isEmpty()) {
            return new Rejected("pumpCode and deviceTxId missing: no transaction identity to deduplicate on");
        }
        pumpCode = truncate(pumpCode, PUMP_CODE_MAX, "pumpCode", notes);

        String prefix = station + "-";
        if (txId == null) {
            txId = prefix + dispenser + "-" + pumpCode;
            notes.add("deviceTxId missing -> derived " + txId);
        } else if (!txId.startsWith(prefix)) {
            txId = prefix + txId;
            notes.add("deviceTxId prefixed with station");
        }
        if (txId.length() > TX_ID_MAX) {
            String hashed = prefix + "h" + sha256(txId).substring(0, TX_ID_MAX - prefix.length() - 1);
            notes.add("deviceTxId too long, replaced by hash " + hashed);   // tất định -> vẫn chống trùng
            txId = hashed;
        }

        // --- Mô tả ---
        String fuel = clean(text(body, "fuelType"));
        if (fuel != null) fuel = truncate(fuel, FUEL_MAX, "fuelType", notes);

        OffsetDateTime finishedAt = time(body.get("finishedAt"), notes);
        if (finishedAt != null && (finishedAt.isBefore(EARLIEST_PLAUSIBLE)
                || finishedAt.toInstant().isAfter(now.plusSeconds(86_400)))) {
            notes.add("finishedAt " + finishedAt + " implausible (device clock?) - kept, use receivedAt");
        }

        // --- Giao dịch BÙ (firmware 0.7.0+, CLAUDE.md §14 mục 12/14.13) ---
        // Gửi tới CÙNG endpoint này, không phải loại bản ghi riêng -> không có field thì gapFill mặc định false,
        // giao dịch xử lý y hệt bình thường. gapReason do thiết bị tự đặt, không whitelist cứng ở backend.
        boolean gapFill = Boolean.TRUE.equals(bool(body, "gapFill"));
        String gapReason = null;
        BigDecimal gapMetaAmount = null, gapMetaVolume = null;
        if (gapFill) {
            gapReason = clean(text(body, "gapReason"));
            if (gapReason != null) gapReason = truncate(gapReason, GAP_REASON_MAX, "gapReason", notes);
            JsonNode meta = body.get("gapMeta");
            if (meta != null && meta.isObject()) {
                gapMetaAmount = number(meta, "lastActiveAmount", notes);
                gapMetaVolume = number(meta, "lastActiveVolume", notes);
                if (gapMetaAmount != null) gapMetaAmount = scale(gapMetaAmount, 2, "gapMeta.lastActiveAmount", notes);
                if (gapMetaVolume != null) gapMetaVolume = scale(gapMetaVolume, 3, "gapMeta.lastActiveVolume", notes);
            }
        }

        return new Accepted(new DeviceTransaction(txId, station, dispenser, pumpCode, fuel, price, volume, amount,
            finishedAt, null, gapFill, gapReason, gapMetaAmount, gapMetaVolume), List.copyOf(notes));
    }

    private static Boolean bool(JsonNode body, String field) {
        JsonNode v = body.get(field);
        if (v == null || v.isNull()) return null;
        if (v.isBoolean()) return v.booleanValue();
        String s = v.asText().trim();
        return "true".equalsIgnoreCase(s) || "1".equals(s) ? Boolean.TRUE
            : "false".equalsIgnoreCase(s) || "0".equals(s) ? Boolean.FALSE : null;
    }

    private static String text(JsonNode body, String field) {
        JsonNode node = body.get(field);
        if (node == null || node.isNull() || !node.isValueNode()) return null;
        return node.asText();
    }

    private static BigDecimal number(JsonNode body, String field, List<String> notes) {
        JsonNode node = body.get(field);
        if (node == null || node.isNull()) return null;
        if (node.isNumber()) return node.decimalValue();
        if (node.isTextual()) {
            String s = node.asText().trim().replace(" ", "");
            if (s.indexOf(',') >= 0 && s.indexOf('.') < 0 && s.indexOf(',') == s.lastIndexOf(',')) s = s.replace(',', '.');
            try {
                BigDecimal value = new BigDecimal(s);
                notes.add(field + " given as string");
                return value;
            } catch (NumberFormatException e) {
                notes.add(field + " unparseable: '" + abbreviate(node.asText()) + "'");
                return null;
            }
        }
        notes.add(field + " has unexpected type " + node.getNodeType());
        return null;
    }

    private static BigDecimal scale(BigDecimal value, int scale, String field, List<String> notes) {
        if (value.scale() <= scale) return value;
        BigDecimal rounded = value.setScale(scale, RoundingMode.HALF_UP);
        if (rounded.compareTo(value) != 0) notes.add(field + " rounded " + value.toPlainString() + " -> " + rounded.toPlainString());
        return rounded;
    }

    private static OffsetDateTime time(JsonNode node, List<String> notes) {
        if (node == null || node.isNull()) return null;
        String s = node.asText().trim();
        if (s.isEmpty()) return null;
        try {
            return OffsetDateTime.parse(s);
        } catch (DateTimeParseException ignored) {
            // thử dạng không có múi giờ -> giờ Việt Nam
        }
        try {
            OffsetDateTime value = LocalDateTime.parse(s).atOffset(VIETNAM);
            notes.add("finishedAt without offset, assumed +07:00");
            return value;
        } catch (DateTimeParseException e) {
            notes.add("finishedAt unparseable: '" + abbreviate(s) + "' - dropped, use receivedAt");
            return null;
        }
    }

    /** Bỏ ký tự điều khiển (kể cả NUL — Postgres TEXT không chứa được), trim; rỗng -> null. */
    static String clean(String s) {
        if (s == null) return null;
        String cleaned = s.replaceAll("\\p{Cntrl}", "").trim();
        return cleaned.isEmpty() ? null : cleaned;
    }

    private static String truncate(String s, int max, String field, List<String> notes) {
        if (s.length() <= max) return s;
        notes.add(field + " truncated to " + max + " chars");
        return s.substring(0, max);
    }

    private static String abbreviate(String s) {
        String c = s.replaceAll("\\p{Cntrl}", "?");
        return c.length() > 40 ? c.substring(0, 40) + "..." : c;
    }

    private static String sha256(String s) {
        try {
            return HexFormat.of().formatHex(MessageDigest.getInstance("SHA-256").digest(s.getBytes(StandardCharsets.UTF_8)));
        } catch (NoSuchAlgorithmException e) {
            throw new IllegalStateException(e);
        }
    }
}
