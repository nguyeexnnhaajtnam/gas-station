package vn.gasstation.ingest.application;

import java.util.List;

public record IngestOutcome(IngestResult result, String deviceTxId, List<String> notes, Long quarantineId) {}
