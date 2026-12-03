#pragma once

#include <Arduino.h>
#include "AppConfig.h"

namespace app {

enum class LogLevel : uint8_t { Info, Warning, Error };

struct __attribute__((packed)) HistoryPoint {
  int16_t temperature10;
  uint16_t humidity10;
  uint32_t uptimeSeconds;
};

struct __attribute__((packed)) PersistentHistoryPoint {
  uint32_t epochSeconds;
  int16_t temperature10;
  uint16_t humidity10;
};

struct SensorSnapshot {
  bool valid = false;
  bool stale = true;
  float temperature = NAN;
  float humidity = NAN;
  float minTemperature = NAN;
  float maxTemperature = NAN;
  float avgTemperature = NAN;
  float minHumidity = NAN;
  float maxHumidity = NAN;
  float avgHumidity = NAN;
  uint32_t lastReadMs = 0;
  uint32_t validReads = 0;
  uint32_t errors = 0;
};

struct CryptoPairSetting {
  char provider[12];
  char symbol[24];
  char quote[8];
};

struct StoredServer {
  char name[24];
  char host[16];
  char protocol[12];
};

struct ServerPingState {
  bool checked = false;
  bool reachable = false;
  bool degraded = false;
  uint8_t replies = 0;
  uint8_t attempts = 3;
  uint16_t averageMs = 0;
  uint32_t checkedAtMs = 0;
};

struct __attribute__((packed)) ServerPingPoint {
  uint32_t uptimeSeconds;
  uint16_t milliseconds;
  uint8_t reachable;
};

struct DeviceSettings {
  uint32_t magic;
  uint16_t version;
  uint16_t size;
  uint32_t sensorIntervalMs;
  uint32_t cryptoIntervalMs;
  float alertTemperatureHigh;
  float alertHumidityHigh;
  int32_t utcOffsetSeconds;
  uint8_t darkTheme;
  uint8_t otaEnabled;
  uint8_t cryptoEnabled;
  uint8_t pairCount;
  uint8_t serverCount;
  uint32_t serverPingStepMs;
  char hostname[25];
  char wifiSsid[33];
  char wifiPassword[65];
  char otaPassword[33];
  uint8_t gpioMode[17];
  uint8_t gpioState[17];
  CryptoPairSetting pairs[kMaxCryptoPairs];
  StoredServer servers[kMaxServers];
  uint32_t checksum;
};

struct CryptoQuote {
  bool configured = false;
  bool valid = false;
  bool futures = false;
  bool attempted = false;
  bool lastAttemptOk = false;
  char provider[16]{};
  char symbol[24]{};
  char quote[8]{};
  char label[24]{};
  char category[12]{};
  float price = NAN;
  float previousPrice = NAN;
  uint32_t updatedAtMs = 0;
  uint32_t lastAttemptMs = 0;
  char error[48]{};
};

struct EventEntry {
  uint32_t uptimeSeconds;
  LogLevel level;
  char message[64];
};

}  // namespace app
