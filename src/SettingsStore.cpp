#include "SettingsStore.h"
#include "LocalConfig.h"

#include <IPAddress.h>
#include <cstring>

namespace app {
namespace {

void copyText(char* destination, size_t size, const char* source) {
  if (!size) return;
  strncpy(destination, source ? source : "", size - 1);
  destination[size - 1] = '\0';
}

}  // namespace

bool SettingsStore::begin() {
  EEPROM.begin(kEepromSize);
  EEPROM.get(0, settings_);
  const bool valid = settings_.magic == kSettingsMagic &&
                     settings_.version == kSettingsVersion &&
                     settings_.size == sizeof(DeviceSettings) &&
                     settings_.checksum == checksum(settings_);
  bool saveRequired = false;
  if (!valid) {
    resetDefaults();
    saveRequired = true;
  }

#if VRG_CONFIG_WIFI_ENABLED
  if (VRG_CONFIG_WIFI_SSID[0] != '\0' &&
      (strcmp(settings_.wifiSsid, VRG_CONFIG_WIFI_SSID) != 0 ||
       strcmp(settings_.wifiPassword, VRG_CONFIG_WIFI_PASSWORD) != 0)) {
    copyText(settings_.wifiSsid, sizeof(settings_.wifiSsid), VRG_CONFIG_WIFI_SSID);
    copyText(settings_.wifiPassword, sizeof(settings_.wifiPassword), VRG_CONFIG_WIFI_PASSWORD);
    saveRequired = true;
  }
#endif

  if (saveRequired) return save();
  return true;
}

const DeviceSettings& SettingsStore::get() const { return settings_; }

DeviceSettings& SettingsStore::mutableSettings() { return settings_; }

void SettingsStore::resetDefaults() {
  memset(&settings_, 0, sizeof(settings_));
  settings_.magic = kSettingsMagic;
  settings_.version = kSettingsVersion;
  settings_.size = sizeof(DeviceSettings);
  settings_.sensorIntervalMs = kDefaultSensorIntervalMs;
  settings_.cryptoIntervalMs = kDefaultCryptoIntervalMs;
  settings_.alertTemperatureHigh = 30.0F;
  settings_.alertHumidityHigh = 80.0F;
  settings_.utcOffsetSeconds = 4 * 3600;
  settings_.darkTheme = 1;
  settings_.otaEnabled = 0;
  settings_.cryptoEnabled = 1;
  settings_.serverPingStepMs = kDefaultServerPingStepMs;
  copyText(settings_.hostname, sizeof(settings_.hostname), "vrg-esp8266");
  settings_.pairCount = 2;
  copyText(settings_.pairs[0].provider, sizeof(settings_.pairs[0].provider), "binance");
  copyText(settings_.pairs[0].symbol, sizeof(settings_.pairs[0].symbol), "BTCUSDT");
  copyText(settings_.pairs[0].quote, sizeof(settings_.pairs[0].quote), "USDT");
  copyText(settings_.pairs[1].provider, sizeof(settings_.pairs[1].provider), "binance");
  copyText(settings_.pairs[1].symbol, sizeof(settings_.pairs[1].symbol), "ETHUSDT");
  copyText(settings_.pairs[1].quote, sizeof(settings_.pairs[1].quote), "USDT");
  settings_.serverCount = 0;
}

bool SettingsStore::validate(DeviceSettings& value) const {
  if (value.sensorIntervalMs < kMinSensorIntervalMs ||
      value.sensorIntervalMs > kMaxSensorIntervalMs) return false;
  if (value.cryptoIntervalMs < kMinCryptoIntervalMs ||
      value.cryptoIntervalMs > kMaxCryptoIntervalMs) return false;
  if (value.alertTemperatureHigh < -20.0F || value.alertTemperatureHigh > 80.0F) return false;
  if (value.alertHumidityHigh < 0.0F || value.alertHumidityHigh > 100.0F) return false;
  if (value.utcOffsetSeconds < -43200 || value.utcOffsetSeconds > 50400) return false;
  if (!value.hostname[0] || strlen(value.hostname) > 24) return false;
  if (value.pairCount > kMaxCryptoPairs) return false;
  if (value.serverCount > kMaxServers) return false;
  if (value.serverPingStepMs < kMinServerPingStepMs ||
      value.serverPingStepMs > kMaxServerPingStepMs) return false;
  value.magic = kSettingsMagic;
  value.version = kSettingsVersion;
  value.size = sizeof(DeviceSettings);
  value.hostname[sizeof(value.hostname) - 1] = '\0';
  value.wifiSsid[sizeof(value.wifiSsid) - 1] = '\0';
  value.wifiPassword[sizeof(value.wifiPassword) - 1] = '\0';
  value.otaPassword[sizeof(value.otaPassword) - 1] = '\0';
  for (uint8_t i = 0; i < value.pairCount; ++i) {
    value.pairs[i].provider[sizeof(value.pairs[i].provider) - 1] = '\0';
    value.pairs[i].symbol[sizeof(value.pairs[i].symbol) - 1] = '\0';
    value.pairs[i].quote[sizeof(value.pairs[i].quote) - 1] = '\0';
    if (!value.pairs[i].provider[0] || !value.pairs[i].symbol[0] || !value.pairs[i].quote[0]) {
      return false;
    }
  }
  for (uint8_t pin = 0; pin < 17; ++pin) {
    if (value.gpioMode[pin] > 1 || value.gpioState[pin] > 1) return false;
  }
  for (uint8_t i = 0; i < value.serverCount; ++i) {
    value.servers[i].name[sizeof(value.servers[i].name) - 1] = '\0';
    value.servers[i].host[sizeof(value.servers[i].host) - 1] = '\0';
    value.servers[i].protocol[sizeof(value.servers[i].protocol) - 1] = '\0';
    IPAddress address;
    if (!value.servers[i].name[0] || !address.fromString(value.servers[i].host) ||
        !value.servers[i].protocol[0]) return false;
  }
  if (value.otaEnabled && strlen(value.otaPassword) < 8) return false;
  return true;
}

bool SettingsStore::save() {
  if (!validate(settings_)) return false;
  settings_.checksum = checksum(settings_);
  EEPROM.put(0, settings_);
  return EEPROM.commit();
}

uint32_t SettingsStore::checksum(const DeviceSettings& value) const {
  const uint8_t* bytes = reinterpret_cast<const uint8_t*>(&value);
  const size_t length = offsetof(DeviceSettings, checksum);
  uint32_t crc = 0xFFFFFFFFUL;
  for (size_t i = 0; i < length; ++i) {
    crc ^= bytes[i];
    for (uint8_t bit = 0; bit < 8; ++bit) {
      crc = (crc >> 1) ^ (0xEDB88320UL & (0UL - (crc & 1UL)));
    }
  }
  return ~crc;
}

}  // namespace app
