#pragma once

#include "AppTypes.h"
#include "EventLog.h"

namespace app {

class ServerMonitor {
 public:
  explicit ServerMonitor(EventLog& log);
  void begin(const DeviceSettings& settings);
  void loop(const DeviceSettings& settings);
  void syncConfiguration(const DeviceSettings& settings);
  const ServerPingState& state(uint8_t index) const;
  uint8_t historySize(uint8_t index) const;
  const ServerPingPoint& historyAtChronological(uint8_t serverIndex,
                                                 uint8_t pointIndex) const;
  bool add(DeviceSettings& settings, const char* name, const char* host,
           const char* protocol, const char*& error);
  bool remove(DeviceSettings& settings, uint8_t index, const char*& error);

 private:
  EventLog& log_;
  ServerPingState states_[kMaxServers]{};
  ServerPingPoint history_[kMaxServers][kServerHistoryCapacity]{};
  uint8_t historyCount_[kMaxServers]{};
  uint8_t historyNext_[kMaxServers]{};
  uint8_t failureStreak_[kMaxServers]{};
  uint8_t pingIndex_ = 0;
  uint8_t configuredCount_ = 0;
  uint32_t lastStepMs_ = 0;
};

}  // namespace app
