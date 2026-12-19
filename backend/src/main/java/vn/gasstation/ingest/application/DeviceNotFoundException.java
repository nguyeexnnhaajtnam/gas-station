package vn.gasstation.ingest.application;

public class DeviceNotFoundException extends RuntimeException {
    public DeviceNotFoundException(String stationCode) { super("Device not registered: " + stationCode); }
}
