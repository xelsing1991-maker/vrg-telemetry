#pragma once

#include "AppTypes.h"
#include "EventLog.h"

namespace app {

class GpioManager {
 public:
  explicit GpioManager(EventLog& log);
  void apply(const DeviceSettings& settings);
  bool canConfigure(uint8_t gpio) const;
  const char* boardLabel(uint8_t gpio) const;
  const char* reservation(uint8_t gpio) const;

 private:
  EventLog& log_;
};

}  // namespace app

