package vn.gasstation.ingest.application;

import org.slf4j.Logger;
import org.slf4j.LoggerFactory;
import org.springframework.beans.factory.ObjectProvider;
import org.springframework.boot.autoconfigure.condition.ConditionalOnProperty;
import org.springframework.context.annotation.Configuration;
import org.springframework.scheduling.annotation.EnableScheduling;
import org.springframework.scheduling.annotation.Scheduled;

import java.time.Instant;
import java.util.ArrayList;

/**
 * Định kỳ ghi WARN cho mọi thiết bị có cảnh báo (giao dịch kẹt trong /BAD trên thẻ SD, payload bị cách ly
 * trên server, mất liên lạc, lệch đối soát...). Log luôn có; nếu bật Telegram (app.alerts.telegram.enabled)
 * thì thêm 1 tin nhắn gộp mỗi chu kỳ, đã lọc trùng/giới hạn tần suất qua {@link AlertDigest}.
 */
@Configuration
@EnableScheduling
@ConditionalOnProperty(name = "app.ingest.alerts.enabled", havingValue = "true", matchIfMissing = true)
public class DeviceAlertMonitor {
    private static final Logger log = LoggerFactory.getLogger(DeviceAlertMonitor.class);
    private final IngestService service;
    private final ObjectProvider<AlertDigest> digest;
    private final ObjectProvider<AlertChannel> channel;

    public DeviceAlertMonitor(IngestService service, ObjectProvider<AlertDigest> digest,
                              ObjectProvider<AlertChannel> channel) {
        this.service = service;
        this.digest = digest;
        this.channel = channel;
    }

    @Scheduled(initialDelayString = "${app.ingest.alerts.initial-delay:PT1M}",
               fixedDelayString = "${app.ingest.alerts.interval:PT15M}")
    public void check() {
        Instant now = Instant.now();
        var entries = new ArrayList<AlertDigest.Entry>();
        service.devices().forEach(d -> {
            var alerts = d.alerts(now);
            entries.add(new AlertDigest.Entry(d.stationCode(), alerts));
            if (!alerts.isEmpty()) {
                log.warn("event=device.alert station={} alerts={} lastSeen={} fw={}",
                    d.stationCode(), alerts, d.lastSeenAt(), d.firmwareVersion());
            }
        });
        AlertDigest dg = digest.getIfAvailable();
        AlertChannel ch = channel.getIfAvailable();
        if (dg == null || ch == null) return;
        dg.evaluate(now, entries).ifPresent(text -> {
            if (ch.send(text)) dg.confirmSent();   // lỗi gửi -> chu kỳ sau báo lại
        });
    }
}
