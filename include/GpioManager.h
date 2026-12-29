#pragma once

#include "AppTypes.h"
#include "EventLog.h"

namespace app {

class GpioManager {
 public:
  struct LightCalibration {
    uint16_t dark = 1000;
    uint16_t bright = 327;
    uint8_t enabled = 0;
    uint8_t version = 3;
    uint16_t padding = 0;
    uint8_t threshold = 40;
    uint8_t reserved = 0;
    bool valid() const {
      return version == 3 && enabled <= 1 && dark <= 1023 && bright <= 1023 && dark != bright &&
             threshold > 0 && threshold < 100;
    }
  };
  struct Sample {
    uint8_t light;   // 0 unavailable, 1..101 = 0..100%
    uint8_t reserved;
    uint8_t threshold;
  };
  explicit GpioManager(EventLog& log);
  void apply(const DeviceSettings& settings);
  void loadLight();
  bool saveLight(const LightCalibration& value);
  const LightCalibration& light() const { return light_; }
  int lightPercent(int raw) const;
  int rawLight() const { return filteredRaw_ < 0 ? analogRead(A0) : filteredRaw_; }
  void poll();
  Sample sample() const;
  bool isLit() const { return lit_ < 0 ? lightPercent(rawLight()) >= light_.threshold : lit_ == 1; }
  bool canConfigure(uint8_t gpio) const;
  const char* boardLabel(uint8_t gpio) const;
  const char* reservation(uint8_t gpio) const;

 private:
  int16_t filteredRaw_ = -1;
  int8_t lit_ = -1;
  uint8_t pending_ = 0;
  uint32_t lastPollMs_ = 0;
  LightCalibration light_;
  EventLog& log_;
};

}  // namespace app

