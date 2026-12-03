#include "WifiManager.h"
#include "LocalConfig.h"

#include <cstring>
#include <time.h>

namespace app {

WifiManager::WifiManager(EventLog& log) : log_(log) {}

void WifiManager::begin(const DeviceSettings& settings) {
  WiFi.persistent(false);
  WiFi.setAutoReconnect(true);
#if VRG_FORCE_ACCESS_POINT
  forcedAccessPoint_ = true;
  startAccessPoint(settings);
  return;
#endif
  if (!connectStation(settings)) startAccessPoint(settings);
}

bool WifiManager::connectStation(const DeviceSettings& settings) {
  WiFi.mode(WIFI_STA);
  WiFi.hostname(settings.hostname);
  if (settings.wifiSsid[0]) {
    WiFi.begin(settings.wifiSsid, settings.wifiPassword);
  } else {
    WiFi.begin();
  }
  const uint32_t started = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - started < kWifiConnectTimeoutMs) {
    delay(200);
    yield();
  }
  if (WiFi.status() != WL_CONNECTED) {
    log_.add(LogLevel::Warning, "Wi-Fi connection failed; recovery AP started");
    return false;
  }
  apMode_ = false;
  log_.add(LogLevel::Info, "Wi-Fi connected");
  configTime(settings.utcOffsetSeconds, 0, "pool.ntp.org", "time.google.com");
  return true;
}

void WifiManager::startAccessPoint(const DeviceSettings& settings) {
  apMode_ = true;
  WiFi.mode(WIFI_AP_STA);
  char chipId[7];
  snprintf(chipId, sizeof(chipId), "%06X", ESP.getChipId());
  apName_ = strlen(VRG_CONFIG_AP_SSID) > 0
                ? String(VRG_CONFIG_AP_SSID)
                : String(F("VRG-Setup-")) + chipId;
  const String password = strlen(VRG_CONFIG_AP_PASSWORD) >= 8
                              ? String(VRG_CONFIG_AP_PASSWORD)
                              : String(F("vrg-")) + chipId;
  WiFi.softAP(apName_.c_str(), password.c_str());
  dns_.start(53, "*", WiFi.softAPIP());
  log_.add(LogLevel::Warning, "Recovery access point active");
  configTime(settings.utcOffsetSeconds, 0, "pool.ntp.org");
}

void WifiManager::loop(const DeviceSettings& settings) {
  if (!timeSynchronized_ && time(nullptr) >= static_cast<time_t>(kMinimumValidEpoch)) {
    timeSynchronized_ = true;
    timeSynchronizedAtMs_ = millis();
    log_.add(LogLevel::Info, "Internet time synchronized");
  }
  if (apMode_) {
    dns_.processNextRequest();
    if (forcedAccessPoint_) return;
  }
  if (WiFi.status() == WL_CONNECTED) {
    if (apMode_) {
      dns_.stop();
      WiFi.softAPdisconnect(true);
      apMode_ = false;
      log_.add(LogLevel::Info, "Recovery AP stopped after Wi-Fi reconnect");
    }
    return;
  }
  if (millis() - lastRetryMs_ < kWifiRetryIntervalMs) return;
  lastRetryMs_ = millis();
  if (settings.wifiSsid[0]) WiFi.begin(settings.wifiSsid, settings.wifiPassword);
}

bool WifiManager::accessPointMode() const { return apMode_; }

String WifiManager::accessPointName() const { return apName_; }

bool WifiManager::timeSynchronized() const { return timeSynchronized_; }

uint32_t WifiManager::timeSynchronizedAgeMs() const {
  return timeSynchronized_ ? millis() - timeSynchronizedAtMs_ : 0;
}

}  // namespace app
