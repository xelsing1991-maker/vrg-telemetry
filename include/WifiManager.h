#pragma once

#include <DNSServer.h>
#include <ESP8266WiFi.h>
#include "AppTypes.h"
#include "EventLog.h"

namespace app {

class WifiManager {
 public:
  explicit WifiManager(EventLog& log);
  void begin(const DeviceSettings& settings);
  void loop(const DeviceSettings& settings);
  bool accessPointMode() const;
  String accessPointName() const;
  bool timeSynchronized() const;
  uint32_t timeSynchronizedAgeMs() const;
  uint32_t firstSyncSeconds() const { return firstSyncSeconds_; }
  uint32_t connectedSince() const { return connectedSince_; }
  uint16_t disconnects() const { return disconnects_; }

 private:
  bool connectStation(const DeviceSettings& settings);
  void startAccessPoint(const DeviceSettings& settings);

  EventLog& log_;
  DNSServer dns_;
  bool apMode_ = false;
  bool forcedAccessPoint_ = false;
  uint32_t lastRetryMs_ = 0;
  uint32_t timeSynchronizedAtMs_ = 0;
  uint32_t firstSyncSeconds_ = 0;
  uint32_t connectedSince_ = 0;
  uint16_t disconnects_ = 0;
  bool wasConnected_ = false;
  bool timeSynchronized_ = false;
  String apName_;
};

}  // namespace app
