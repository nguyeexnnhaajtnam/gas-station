package vn.gasstation.ingest.application;

/** Authenticated device sent a payload that violates ingest rules (e.g. deviceTxId without station prefix). */
public class IngestRejectedException extends RuntimeException {
    public IngestRejectedException(String message) { super(message); }
}
