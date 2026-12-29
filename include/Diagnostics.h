#pragma once

#include <ESP8266WebServer.h>
#include "GpioManager.h"
#include "SensorManager.h"
#include "WifiManager.h"

namespace app {

class Diagnostics {
 public:
  void setFilesystemReady(bool ready) { archiveReady_ = ready; }
  bool archiveReady() const { return archiveReady_; }
  uint32_t lastSample() const { return lastSample_; }
  void sample(const WifiManager& wifi,
              const SensorManager& sensors, uint32_t intervalMs, EventLog& log, const GpioManager& gpio);
  void sendHistory(ESP8266WebServer& server) const;

 private:
  struct Reading {
    uint32_t epoch, uptime;
    uint16_t heap, block, stack, drops, errors;
    int8_t rssi;
    uint8_t fragmentation;
  };
  struct Record {
    Reading value;
    // On ESP8266 the upper three bytes of the old reset reason were always zero.
    // Old entries decode as unavailable sensors without changing the file layout.
    uint8_t reason;
    GpioManager::Sample modules;
    uint32_t reserved[3];  // Keep the original file stride.
  };
  static_assert(sizeof(Reading) == 20 && sizeof(Record) == 36, "Diagnostic archive format");
  static constexpr uint8_t kMinutes = 60;
  bool append(const Record& record);
  Reading recent_[kMinutes]{};
  GpioManager::Sample modules_[kMinutes]{};
  uint32_t lastPollMs_ = 0;
  uint32_t lastSample_ = 0;
  uint32_t archivedBucket_ = 0;
  uint8_t next_ = 0;
  bool archiveReady_ = false;
};

}  // namespace app
