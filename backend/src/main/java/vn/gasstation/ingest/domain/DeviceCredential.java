package vn.gasstation.ingest.domain;

/** Identity of one SEENGATE master. The API key itself is never stored, only its SHA-256 hash. */
public record DeviceCredential(String stationCode, String apiKeyHash, String stationRef, boolean enabled) {}
