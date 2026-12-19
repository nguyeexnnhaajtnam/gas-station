package vn.gasstation.ingest.notify;

import com.sun.net.httpserver.HttpServer;
import org.junit.jupiter.api.AfterEach;
import org.junit.jupiter.api.Test;

import java.net.InetSocketAddress;
import java.nio.charset.StandardCharsets;
import java.util.concurrent.atomic.AtomicReference;

import static org.assertj.core.api.Assertions.assertThat;

class TelegramAlertChannelTest {
    private HttpServer server;
    private final AtomicReference<String> path = new AtomicReference<>();
    private final AtomicReference<String> body = new AtomicReference<>();

    private String start(int status) throws Exception {
        server = HttpServer.create(new InetSocketAddress("127.0.0.1", 0), 0);
        server.createContext("/", ex -> {
            path.set(ex.getRequestURI().getPath());
            body.set(new String(ex.getRequestBody().readAllBytes(), StandardCharsets.UTF_8));
            byte[] out = "{\"ok\":true}".getBytes(StandardCharsets.UTF_8);
            ex.sendResponseHeaders(status, out.length);
            ex.getResponseBody().write(out);
            ex.close();
        });
        server.start();
        return "http://127.0.0.1:" + server.getAddress().getPort();
    }

    @AfterEach
    void stop() { if (server != null) server.stop(0); }

    @Test
    void postsSendMessageWithChatAndText() throws Exception {
        var ch = new TelegramAlertChannel(start(200), "123:ABC", "-100777");
        assertThat(ch.send("ST01: mất liên lạc")).isTrue();
        assertThat(path.get()).isEqualTo("/bot123:ABC/sendMessage");
        assertThat(body.get()).contains("\"chat_id\":\"-100777\"").contains("ST01: mất liên lạc");
    }

    @Test
    void failureReturnsFalseNotThrow() throws Exception {
        assertThat(new TelegramAlertChannel(start(429), "t", "c").send("x")).isFalse();
        assertThat(new TelegramAlertChannel("http://127.0.0.1:1", "t", "c").send("x")).isFalse();
    }

    @Test
    void longTextIsTruncatedUnderTelegramLimit() throws Exception {
        var ch = new TelegramAlertChannel(start(200), "t", "c");
        assertThat(ch.send("a".repeat(10_000))).isTrue();
        assertThat(body.get().length()).isLessThan(4200);
    }
}
