#pragma once
#include <Arduino.h>
#include <IPAddress.h>
#include "board.h"
#include "fw_logic.h"

#define FW_VERSION "0.7.0"
#define MAX_PUMPS 16

// Backend mặc định — ghi đè bằng /HETHONG/SERVER.TXT (host|port) mà không cần build lại.
// Chỉ HTTP thường: AVR + W5500 không làm TLS. Production đi qua relay HTTP->HTTPS (CLAUDE.md §10A).
#define DEFAULT_BACKEND_HOST "192.168.1.10"
#define DEFAULT_BACKEND_PORT 8080
#define INGEST_PATH "/api/v1/ingest/transaction"

// Thẻ SD (thư viện SD chỉ hỗ trợ tên 8.3)
#define PATH_DEVICE       "/HETHONG/DEVICE.TXT"    // stationCode|apiKey   (BẮT BUỘC)
#define PATH_SOCOT        "/HETHONG/SOCOT.TXT"     // số trụ               (BẮT BUỘC)
#define PATH_MAXSLAVE     "/HETHONG/MAXSLAVE.TXT"  // trần số trụ          (tùy chọn)
#define PATH_SERVER       "/HETHONG/SERVER.TXT"    // host|port            (tùy chọn)
#define PATH_NET          "/HETHONG/NET.TXT"       // ip|gateway|dns|subnet (tùy chọn, không có = DHCP)
#define PATH_THONGTIN_FMT "/HETHONG/THONGTIN/SLAVE%02u.TXT"  // stt|tên NL|kiểu cột|ký hiệu|serial|

#define STATION_CODE_MAX 16
#define API_KEY_MAX      63
#define HOST_MAX         47
#define FUEL_NAME_MAX    23

struct DeviceConfig {
  char stationCode[STATION_CODE_MAX + 1];
  char apiKey[API_KEY_MAX + 1];
  uint8_t pumpCount;                 // địa chỉ trụ 1..pumpCount
  char host[HOST_MAX + 1];
  uint16_t port;
  bool staticIp;
  IPAddress ip, gateway, dns, subnet;
  char fuel[MAX_PUMPS + 1][FUEL_NAME_MAX + 1];  // fuel[addr], addr 1..MAX_PUMPS
};

extern DeviceConfig g_config;

enum class ConfigError : uint8_t { None, NoDeviceFile, BadStationCode, BadApiKey, NoPumpCount };

ConfigError loadConfig(DeviceConfig& cfg);   // gọi sau SD.begin()
bool readLine(const char* path, char* buf, size_t len);
bool field(const char* line, uint8_t index, char* out, size_t len);  // trường thứ index, phân cách '|'
