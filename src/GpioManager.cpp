#include "GpioManager.h"

namespace app {

GpioManager::GpioManager(EventLog& log) : log_(log) {}

bool GpioManager::canConfigure(uint8_t gpio) const {
  return gpio == 4 || gpio == 5 || gpio == 12 || gpio == 14 || gpio == 16;
}

const char* GpioManager::boardLabel(uint8_t gpio) const {
  switch (gpio) {
    case 16: return "D0";
    case 5: return "D1";
    case 4: return "D2";
    case 0: return "D3";
    case 2: return "D4";
    case 14: return "D5";
    case 12: return "D6";
    case 13: return "D7";
    case 15: return "D8";
    case 3: return "RX";
    case 1: return "TX";
    default: return "GPIO";
  }
}

const char* GpioManager::reservation(uint8_t gpio) const {
  if (gpio == kDhtPin) return "DHT11";
  if (gpio == 0 || gpio == 2 || gpio == 15) return "BOOT";
  if (gpio == 1 || gpio == 3) return "UART";
  return canConfigure(gpio) ? "FREE" : "SYSTEM";
}

void GpioManager::apply(const DeviceSettings& settings) {
  const uint8_t safePins[] = {4, 5, 12, 14, 16};
  for (uint8_t gpio : safePins) {
    if (settings.gpioMode[gpio] == 1) {
      digitalWrite(gpio, settings.gpioState[gpio] ? HIGH : LOW);
      pinMode(gpio, OUTPUT);
    } else {
      pinMode(gpio, INPUT);
    }
  }
  log_.add(LogLevel::Info, "Safe GPIO configuration applied");
}

}  // namespace app
