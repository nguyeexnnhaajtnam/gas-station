package vn.gasstation.ingest.domain;

/** Thiết bị gắn với trạm nào. stationRef = Station.id; stationRefCode = tài khoản trạm SeenPro (nếu biết). */
public record StationBinding(String stationCode, String stationRef, String stationRefCode, String stationName,
                             boolean verified) {}
