#include "GpioManager.h"

#include <LittleFS.h>

namespace app {
namespace {
constexpr char kLightFile[] = "/light-v1.bin";
constexpr char kLightTemp[] = "/light-v1.tmp";
}

GpioManager::GpioManager(EventLog& log) : log_(log) {}

void GpioManager::loadLight() {
  if (!LittleFS.exists(kLightFile)) return;
  File f = LittleFS.open(kLightFile, "r");
  if (!f) return;
  LightCalibration value;
  const size_t size = f.size();
  constexpr size_t legacySize = offsetof(LightCalibration, padding);
  if (size != sizeof(value) && size != legacySize) return;
  if (f.read(reinterpret_cast<uint8_t*>(&value), size) != static_cast<int>(size)) return;
  f.close();
  if ((size == legacySize && value.version == 1) || (size == sizeof(value) && value.version == 2)) {
    // Apply the observed A0 endpoints once. Subsequent manual calibration takes priority.
    LightCalibration next;
    next.enabled = value.enabled;
    next.threshold = value.threshold;
    if (!next.valid()) return;
    light_ = value;
    if (!saveLight(next)) {
      light_ = next;
      log_.add(LogLevel::Warning, "Light calibration in RAM only");
    }
    return;
  }
  if (size != sizeof(value)) return;
  if (value.valid()) light_ = value;
}

bool GpioManager::saveLight(const LightCalibration& value) {
  if (!value.valid()) return false;
  if (memcmp(&value, &light_, sizeof(value)) == 0) return true;
  File f = LittleFS.open(kLightTemp, "w");
  if (!f) return false;
  const size_t written = f.write(reinterpret_cast<const uint8_t*>(&value), sizeof(value));
  f.close();
  if (written != sizeof(value) || !LittleFS.rename(kLightTemp, kLightFile)) return false;
  if (value.enabled != light_.enabled) filteredRaw_ = -1;
  lit_ = -1;
  pending_ = 0;
  light_ = value;
  char text[64];
  snprintf_P(text, sizeof(text), PSTR("A0 %s | 0%%=%u 100%%=%u | %u%%"),
             value.enabled ? "ON" : "OFF", value.dark, value.bright, value.threshold);
  log_.add(LogLevel::Info, text);
  return true;
}

int GpioManager::lightPercent(int raw) const {
  if (!light_.enabled) return -1;
  const float pct = 100.0F * (raw - light_.dark) / (int(light_.bright) - light_.dark);
  return constrain(int(pct + 0.5F), 0, 100);
}

void GpioManager::poll() {
  const uint32_t now = millis();
  if (!light_.enabled || now - lastPollMs_ < 250) return;
  lastPollMs_ = now;
  const int raw = analogRead(A0);
  filteredRaw_ = filteredRaw_ < 0 ? raw : (filteredRaw_ + raw + 1) / 2;
  const int pct = lightPercent(filteredRaw_);
  const int limit = light_.threshold;
  const bool next = lit_ < 0 ? pct >= limit :
      lit_ ? pct > max(0, limit - 3) : pct >= min(100, limit + 3);
  if (lit_ == next) { pending_ = 0; return; }
  if (lit_ >= 0 && ++pending_ < 4) return;
  pending_ = 0;
  lit_ = next;
  char text[64];
  snprintf_P(text, sizeof(text), PSTR("%s | A0 %d | %d%%"), next ? "Светло" : "Темно", filteredRaw_, pct);
  log_.add(LogLevel::Info, text);
}

GpioManager::Sample GpioManager::sample() const {
  Sample result{};
  if (light_.enabled) {
    result.light = lightPercent(rawLight()) + 1;
    result.threshold = light_.threshold;
  }
  return result;
}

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
