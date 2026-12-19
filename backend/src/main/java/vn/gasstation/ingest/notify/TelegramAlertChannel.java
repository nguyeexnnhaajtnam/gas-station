package vn.gasstation.ingest.notify;

import org.slf4j.Logger;
import org.slf4j.LoggerFactory;
import org.springframework.http.MediaType;
import org.springframework.http.client.SimpleClientHttpRequestFactory;
import org.springframework.web.client.RestClient;
import org.springframework.web.client.RestClientResponseException;
import vn.gasstation.ingest.application.AlertChannel;

import java.time.Duration;
import java.util.Map;

/**
 * Gửi cảnh báo qua Telegram Bot API (HTTPS, từ BACKEND — thiết bị không bao giờ giữ token bot).
 * Token nằm trong URL nên KHÔNG BAO GIỜ log URL hay message của exception (có thể chứa URL).
 */
public class TelegramAlertChannel implements AlertChannel {
    private static final Logger log = LoggerFactory.getLogger(TelegramAlertChannel.class);
    static final int MAX_TEXT = 4000;   // giới hạn Telegram 4096 ký tự

    private final RestClient http;
    private final String token;
    private final String chatId;

    public TelegramAlertChannel(String baseUrl, String token, String chatId) {
        var factory = new SimpleClientHttpRequestFactory();
        factory.setConnectTimeout(Duration.ofSeconds(5));
        factory.setReadTimeout(Duration.ofSeconds(10));
        this.http = RestClient.builder().baseUrl(baseUrl).requestFactory(factory).build();
        this.token = token;
        this.chatId = chatId;
    }

    @Override
    public boolean send(String text) {
        String body = text.length() > MAX_TEXT ? text.substring(0, MAX_TEXT) + "\n… (cắt bớt, xem log/API)" : text;
        try {
            http.post().uri("/bot{token}/sendMessage", token)
                .contentType(MediaType.APPLICATION_JSON)
                .body(Map.of("chat_id", chatId, "text", body, "disable_web_page_preview", true))
                .retrieve().toBodilessEntity();
            log.info("event=alert.telegram.sent chars={}", body.length());
            return true;
        } catch (RestClientResponseException e) {
            log.warn("event=alert.telegram.failed status={}", e.getStatusCode().value());
        } catch (RuntimeException e) {
            log.warn("event=alert.telegram.failed error={}", e.getClass().getSimpleName());
        }
        return false;
    }
}
