package vn.gasstation.ingest.notify;

import org.slf4j.Logger;
import org.slf4j.LoggerFactory;
import org.springframework.beans.factory.annotation.Value;
import org.springframework.boot.autoconfigure.condition.ConditionalOnProperty;
import org.springframework.context.annotation.Bean;
import org.springframework.context.annotation.Configuration;
import vn.gasstation.ingest.application.AlertChannel;
import vn.gasstation.ingest.application.AlertDigest;

import java.time.Duration;
import java.util.Arrays;
import java.util.Set;
import java.util.stream.Collectors;

/**
 * Bật bằng ALERTS_TELEGRAM_ENABLED=true + TELEGRAM_BOT_TOKEN + TELEGRAM_CHAT_ID (biến môi trường, KHÔNG ghi vào
 * file cấu hình trong repo). Thiếu token/chat-id -> không tạo kênh, chỉ log cảnh báo cấu hình.
 */
@Configuration
@ConditionalOnProperty(name = "app.alerts.telegram.enabled", havingValue = "true")
public class TelegramAlertConfig {
    private static final Logger log = LoggerFactory.getLogger(TelegramAlertConfig.class);

    @Bean
    AlertDigest telegramAlertDigest(@Value("${app.alerts.telegram.types:}") String types,
                                    @Value("${app.alerts.telegram.remind-interval:PT6H}") Duration remind) {
        Set<String> set = Arrays.stream(types.split(",")).map(String::trim).filter(t -> !t.isEmpty())
            .collect(Collectors.toSet());
        return new AlertDigest(set, remind);
    }

    @Bean
    AlertChannel telegramAlertChannel(@Value("${app.alerts.telegram.bot-token:}") String token,
                                      @Value("${app.alerts.telegram.chat-id:}") String chatId,
                                      @Value("${app.alerts.telegram.base-url:https://api.telegram.org}") String baseUrl) {
        if (token.isBlank() || chatId.isBlank()) {
            log.warn("event=alert.telegram.misconfigured - thieu TELEGRAM_BOT_TOKEN hoac TELEGRAM_CHAT_ID, khong gui Telegram");
            return text -> false;
        }
        log.info("event=alert.telegram.enabled chat={}", chatId);
        return new TelegramAlertChannel(baseUrl, token, chatId);
    }
}
