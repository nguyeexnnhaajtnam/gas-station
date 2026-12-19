package vn.gasstation.ingest.application;

/** Unknown/disabled station code or API key mismatch. Deliberately does not say which. */
public class DeviceAuthenticationException extends RuntimeException {
    public DeviceAuthenticationException() { super("Device credentials rejected."); }
}
