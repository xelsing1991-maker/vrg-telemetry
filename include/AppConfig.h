#pragma once

#include <Arduino.h>

namespace app {

// Keep timestamps monotonic past the 32-bit millis() rollover.
inline uint32_t uptimeSeconds() { return static_cast<uint32_t>(micros64() / 1000000ULL); }

constexpr char kAppName[] = "VRG Telemetry";
constexpr char kVersion[] = "1.6.13";
constexpr uint8_t kDhtPin = 13;  // NodeMCU D7
constexpr uint8_t kDhtType = 11;
constexpr uint16_t kHistoryCapacity = 180;
constexpr uint32_t kLiveHistoryStepSeconds = 60;
constexpr uint32_t kPersistentHistoryStepSeconds = 15UL * 60UL;
constexpr uint32_t kArchiveWindow = 90UL * 86400UL;
constexpr uint16_t kPersistentHistoryFileCapacity = kArchiveWindow / kPersistentHistoryStepSeconds;
constexpr uint16_t kPersistentHistoryCapacity = kPersistentHistoryFileCapacity - 96;
constexpr uint16_t kHistoryResponseMaxPoints = 360;
constexpr char kSensorHistoryPath[] = "/dht-history.bin";
constexpr char kSensorHistoryTempPath[] = "/dht-history.tmp";
constexpr char kSensorHistoryBackupPath[] = "/dht-history.bak";
constexpr uint32_t kMinimumValidEpoch = 1609459200UL;
constexpr uint8_t kLogCapacity = 28;
constexpr uint8_t kMaxCryptoPairs = 6;
constexpr uint32_t kDefaultSensorIntervalMs = 10000;
constexpr uint32_t kMinSensorIntervalMs = 5000;
constexpr uint32_t kMaxSensorIntervalMs = 3600000;
constexpr uint32_t kDefaultCryptoIntervalMs = 60000;
constexpr uint32_t kMinCryptoIntervalMs = 30000;
constexpr uint32_t kMaxCryptoIntervalMs = 3600000;
constexpr uint32_t kWifiConnectTimeoutMs = 20000;
constexpr uint32_t kWifiRetryIntervalMs = 15000;
constexpr uint16_t kSettingsVersion = 4;
constexpr uint32_t kSettingsMagic = 0x56524731;  // VRG1
constexpr size_t kEepromSize = 2048;

}  // namespace app
