package vn.gasstation.ingest.api;

import jakarta.servlet.FilterChain;
import jakarta.servlet.ReadListener;
import jakarta.servlet.ServletException;
import jakarta.servlet.ServletInputStream;
import jakarta.servlet.http.HttpServletRequest;
import jakarta.servlet.http.HttpServletRequestWrapper;
import jakarta.servlet.http.HttpServletResponse;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;
import org.springframework.core.Ordered;
import org.springframework.core.annotation.Order;
import org.springframework.stereotype.Component;
import org.springframework.web.filter.OncePerRequestFilter;

import java.io.BufferedReader;
import java.io.ByteArrayInputStream;
import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.InputStreamReader;
import java.nio.charset.StandardCharsets;
import java.util.Collections;
import java.util.Enumeration;

/**
 * Ingest nhận body dạng BYTE THÔ, bất kể Content-Type.
 *
 * <p>Lỗi đã gặp: POST {@code application/x-www-form-urlencoded} (curl mặc định; relay có thể đổi header) làm Spring
 * dựng lại body từ tham số form đã URL-encode thay vì đưa byte gốc -> JSON hỏng -> payload bị cách ly ở dạng đã biến
 * dạng ('+' thành ' ', '&'/'=' cắt đôi). Filter này chạy ĐẦU TIÊN, đọc nguyên byte trước khi ai kịp parse form, rồi
 * đưa lại cho controller dưới dạng {@code application/octet-stream}. Content-Type gốc giữ ở attribute để log.
 */
@Component
@Order(Ordered.HIGHEST_PRECEDENCE)
public class IngestRawBodyFilter extends OncePerRequestFilter {
    public static final String ORIGINAL_CONTENT_TYPE = "ingest.originalContentType";
    static final String PREFIX = "/api/v1/ingest/";
    /** Đọc tối đa chừng này; service tự cách ly bản cắt nếu quá {@code IngestService.MAX_BODY_BYTES}. */
    static final int MAX_READ_BYTES = 256 * 1024;
    private static final Logger log = LoggerFactory.getLogger(IngestRawBodyFilter.class);

    @Override
    protected boolean shouldNotFilter(HttpServletRequest request) {
        return !"POST".equalsIgnoreCase(request.getMethod()) || !request.getRequestURI().startsWith(PREFIX);
    }

    @Override
    protected void doFilterInternal(HttpServletRequest request, HttpServletResponse response, FilterChain chain)
            throws ServletException, IOException {
        byte[] body = readCapped(request.getInputStream());
        String original = request.getContentType();
        if (original != null && !original.toLowerCase().startsWith("application/json")) {
            log.info("event=ingest.non_json_content_type path={} contentType=\"{}\" bytes={} - body taken raw",
                request.getRequestURI(), original, body.length);
        }
        request.setAttribute(ORIGINAL_CONTENT_TYPE, original);
        chain.doFilter(new RawBodyRequest(request, body), response);
    }

    private static byte[] readCapped(InputStream in) throws IOException {
        var out = new ByteArrayOutputStream();
        byte[] buf = new byte[8192];
        int n;
        while ((n = in.read(buf)) != -1) {
            int keep = Math.min(n, MAX_READ_BYTES + 1 - out.size());
            if (keep > 0) out.write(buf, 0, keep);   // phần vượt trần bị bỏ, nhưng vẫn đọc hết để kết nối sạch
        }
        return out.toByteArray();
    }

    static final class RawBodyRequest extends HttpServletRequestWrapper {
        private static final String RAW = "application/octet-stream";
        private final byte[] body;

        RawBodyRequest(HttpServletRequest request, byte[] body) {
            super(request);
            this.body = body;
        }

        @Override public String getContentType() { return RAW; }
        @Override public int getContentLength() { return body.length; }
        @Override public long getContentLengthLong() { return body.length; }

        @Override
        public String getHeader(String name) {
            if ("Content-Type".equalsIgnoreCase(name)) return RAW;
            if ("Content-Length".equalsIgnoreCase(name)) return Integer.toString(body.length);
            return super.getHeader(name);
        }

        @Override
        public Enumeration<String> getHeaders(String name) {
            if ("Content-Type".equalsIgnoreCase(name) || "Content-Length".equalsIgnoreCase(name)) {
                return Collections.enumeration(java.util.List.of(getHeader(name)));
            }
            return super.getHeaders(name);
        }

        // Body đã lấy hết: không còn tham số form nào được parse từ body.
        @Override public String getParameter(String name) { return null; }
        @Override public java.util.Map<String, String[]> getParameterMap() { return java.util.Map.of(); }
        @Override public Enumeration<String> getParameterNames() { return Collections.emptyEnumeration(); }
        @Override public String[] getParameterValues(String name) { return null; }

        @Override
        public ServletInputStream getInputStream() {
            var in = new ByteArrayInputStream(body);
            return new ServletInputStream() {
                @Override public int read() { return in.read(); }
                @Override public int read(byte[] b, int off, int len) { return in.read(b, off, len); }
                @Override public boolean isFinished() { return in.available() == 0; }
                @Override public boolean isReady() { return true; }
                @Override public void setReadListener(ReadListener listener) { throw new UnsupportedOperationException(); }
            };
        }

        @Override
        public BufferedReader getReader() {
            return new BufferedReader(new InputStreamReader(new ByteArrayInputStream(body), StandardCharsets.UTF_8));
        }
    }
}
