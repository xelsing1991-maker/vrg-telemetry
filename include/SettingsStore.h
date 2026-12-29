#pragma once

#include <EEPROM.h>
#include "AppTypes.h"

namespace app {

class SettingsStore {
 public:
  bool begin();
  const DeviceSettings& get() const;
  DeviceSettings& mutableSettings();
  bool save();
  bool save(DeviceSettings& candidate);
  void resetDefaults();
  bool validate(DeviceSettings& candidate) const;

 private:
  DeviceSettings settings_{};
  uint32_t checksum(const DeviceSettings& value) const;
};

}  // namespace app

