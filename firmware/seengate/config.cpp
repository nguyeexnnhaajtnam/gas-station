#include "config.h"
#include <SD.h>
#include "log.h"

DeviceConfig g_config;

static void trim(char* s) {
  // bỏ BOM UTF-8 (file sửa bằng Notepad) và khoảng trắng hai đầu
  if ((uint8_t)s[0] == 0xEF && (uint8_t)s[1] == 0xBB && (uint8_t)s[2] == 0xBF) memmove(s, s + 3, strlen(s + 3) + 1);
  size_t start = 0;
  while (s[start] == ' ' || s[start] == '\t') start++;
  if (start) memmove(s, s + start, strlen(s + start) + 1);
  size_t n = strlen(s);
  while (n && (s[n - 1] == ' ' || s[n - 1] == '\t' || s[n - 1] == '\r' || s[n - 1] == '\n')) s[--n] = 0;
}

bool readLine(const char* path, char* buf, size_t len) {
  buf[0] = 0;
  File f = SD.open(path, FILE_READ);
  if (!f) return false;
  size_t n = 0;
  while (f.available() && n < len - 1) {
    int c = f.read();
    if (c == '\r' || c == '\n') { if (n == 0) continue; break; }  // bỏ dòng trống đầu file
    buf[n++] = (char)c;
  }
  buf[n] = 0;
  f.close();
  trim(buf);
  return buf[0] != 0;
}

bool field(const char* line, uint8_t index, char* out, size_t len) {
  out[0] = 0;
  const char* p = line;
  for (uint8_t i = 0; i < index; i++) {
    p = strchr(p, '|');
    if (!p) return false;
    p++;
  }
  const char* end = strchr(p, '|');
  size_t n = end ? (size_t)(end - p) : strlen(p);
  if (n >= len) n = len - 1;
  memcpy(out, p, n);
  out[n] = 0;
  trim(out);
  return true;
}

static bool validStationCode(const char* s) {   // phải khớp backend: ^[A-Za-z0-9_]{1,16}$  (không có '-', vì '-' phân cách txid)
  size_t n = strlen(s);
  if (n == 0 || n > STATION_CODE_MAX) return false;
  for (size_t i = 0; i < n; i++) if (!isalnum(s[i]) && s[i] != '_') return false;
  return true;
}

static bool validApiKey(const char* s) {        // đi thẳng vào header HTTP -> chỉ ký tự an toàn
  size_t n = strlen(s);
  if (n < 8 || n > API_KEY_MAX) return false;
  for (size_t i = 0; i < n; i++) if (!isalnum(s[i]) && s[i] != '_' && s[i] != '-') return false;
  return true;
}

static uint8_t readNumber(const char* path, uint8_t fallback) {
  char line[8];
  if (!readLine(path, line, sizeof line)) return fallback;
  int v = atoi(line);
  return v > 0 && v < 256 ? (uint8_t)v : fallback;
}

ConfigError loadConfig(DeviceConfig& cfg) {
  memset(&cfg, 0, sizeof cfg);
  char line[128];

  if (!readLine(PATH_DEVICE, line, sizeof line)) return ConfigError::NoDeviceFile;
  field(line, 0, cfg.stationCode, sizeof cfg.stationCode);
  field(line, 1, cfg.apiKey, sizeof cfg.apiKey);
  if (!validStationCode(cfg.stationCode)) return ConfigError::BadStationCode;
  if (!validApiKey(cfg.apiKey)) return ConfigError::BadApiKey;

  uint8_t socot = readNumber(PATH_SOCOT, 0);
  uint8_t maxSlave = readNumber(PATH_MAXSLAVE, MAX_PUMPS);
  cfg.pumpCount = min(socot, min(maxSlave, (uint8_t)MAX_PUMPS));
  if (cfg.pumpCount == 0) return ConfigError::NoPumpCount;

  strlcpy(cfg.host, DEFAULT_BACKEND_HOST, sizeof cfg.host);
  cfg.port = DEFAULT_BACKEND_PORT;
  if (readLine(PATH_SERVER, line, sizeof line)) {
    char port[8];
    field(line, 0, cfg.host, sizeof cfg.host);
    if (field(line, 1, port, sizeof port) && atol(port) > 0) cfg.port = (uint16_t)atol(port);
  }

  if (readLine(PATH_NET, line, sizeof line)) {
    char ip[16], gw[16], dns[16], mask[16];
    field(line, 0, ip, sizeof ip); field(line, 1, gw, sizeof gw);
    field(line, 2, dns, sizeof dns); field(line, 3, mask, sizeof mask);
    cfg.staticIp = cfg.ip.fromString(ip) && cfg.gateway.fromString(gw)
                && cfg.dns.fromString(dns) && cfg.subnet.fromString(mask);
    if (!cfg.staticIp) LOGF("NET.TXT sai dinh dang -> dung DHCP");
  }

  for (uint8_t a = 1; a <= cfg.pumpCount; a++) {
    char path[40];
    snprintf_P(path, sizeof path, PSTR(PATH_THONGTIN_FMT), a);
    if (readLine(path, line, sizeof line)) {
      field(line, 1, cfg.fuel[a], sizeof cfg.fuel[a]);
      sanitizeFuelName(cfg.fuel[a]);
    }
  }
  return ConfigError::None;
}
