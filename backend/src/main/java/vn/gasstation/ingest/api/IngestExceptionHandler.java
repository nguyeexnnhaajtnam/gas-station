package vn.gasstation.ingest.api;

import jakarta.servlet.http.HttpServletRequest;
import org.springframework.core.Ordered;
import org.springframework.core.annotation.Order;
import org.springframework.http.HttpStatus;
import org.springframework.http.ResponseEntity;
import org.springframework.web.bind.annotation.ExceptionHandler;
import org.springframework.web.bind.annotation.RestControllerAdvice;
import vn.gasstation.ingest.application.DeviceAuthenticationException;
import vn.gasstation.ingest.application.DeviceNotFoundException;
import vn.gasstation.ingest.application.IngestRejectedException;
import vn.gasstation.ingest.application.RecordNotFoundException;
import vn.gasstation.ingest.application.StationVerificationException;
import vn.gasstation.shared.api.ApiError;

import java.time.Instant;
import java.util.List;

@RestControllerAdvice
@Order(Ordered.HIGHEST_PRECEDENCE)
public class IngestExceptionHandler {
    @ExceptionHandler(DeviceAuthenticationException.class)
    ResponseEntity<ApiError> unauthorized(DeviceAuthenticationException e, HttpServletRequest request) {
        return error(HttpStatus.UNAUTHORIZED, "DEVICE_UNAUTHORIZED", e.getMessage(), request);
    }

    @ExceptionHandler(DeviceNotFoundException.class)
    ResponseEntity<ApiError> notFound(DeviceNotFoundException e, HttpServletRequest request) {
        return error(HttpStatus.NOT_FOUND, "DEVICE_NOT_FOUND", e.getMessage(), request);
    }

    @ExceptionHandler(RecordNotFoundException.class)
    ResponseEntity<ApiError> recordNotFound(RecordNotFoundException e, HttpServletRequest request) {
        return error(HttpStatus.NOT_FOUND, "RECORD_NOT_FOUND", e.getMessage(), request);
    }

    @ExceptionHandler(StationVerificationException.class)
    ResponseEntity<ApiError> stationNotVerified(StationVerificationException e, HttpServletRequest request) {
        return e.reason() == StationVerificationException.Reason.NOT_FOUND
            ? error(HttpStatus.UNPROCESSABLE_ENTITY, "STATION_NOT_FOUND", e.getMessage(), request)
            : error(HttpStatus.SERVICE_UNAVAILABLE, "STATION_SOURCE_UNAVAILABLE", e.getMessage(), request);
    }

    @ExceptionHandler(IngestRejectedException.class)
    ResponseEntity<ApiError> rejected(IngestRejectedException e, HttpServletRequest request) {
        return error(HttpStatus.BAD_REQUEST, "INGEST_REJECTED", e.getMessage(), request);
    }

    private static ResponseEntity<ApiError> error(HttpStatus status, String code, String message, HttpServletRequest request) {
        return ResponseEntity.status(status)
            .body(new ApiError(Instant.now(), status.value(), code, message, request.getRequestURI(), List.of()));
    }
}
