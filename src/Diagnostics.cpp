#include "Diagnostics.h"

#include <LittleFS.h>
#include <memory>
#include <new>
#include <time.h>

namespace app {
namespace {

constexpr uint32_t kDay = 86400;
constexpr uint32_t kArchiveStep = 900;
constexpr uint8_t kDays = 7;

// Seven sliding days can intersect eight UTC calendar dates.
void filenameFor(uint32_t day, char (&path)[24]) {
  snprintf_P(path, sizeof(path), PSTR("/health-v1-%u.bin"), unsigned(day % (kDays + 1)));
}

uint8_t resetReason() {
  const auto* reset = ESP.getResetInfoPtr();
  return reset ? reset->reason : 255;
}

}  // namespace

bool Diagnostics::append(const Record& record) {
  const uint32_t day = record.value.epoch / kDay;
  char path[24];
  filenameFor(day, path);
  bool sameDay = false;
  if (LittleFS.exists(path)) {
    File previous = LittleFS.open(path, "r");
    Record first{};
    if (!previous) return false;
    if (previous.size()) {
      if (previous.read(reinterpret_cast<uint8_t*>(&first), sizeof(first)) != sizeof(first)) return false;
      sameDay = first.value.epoch / kDay == day;
      if (sameDay && previous.size() % sizeof(Record)) return false;
      // Bound the file even during a reboot loop.
      if (sameDay && previous.size() >= 128 * sizeof(Record)) return true;
    }
  }
  File out = LittleFS.open(path, sameDay ? "a" : "w");
  return out && out.write(reinterpret_cast<const uint8_t*>(&record), sizeof(record)) == sizeof(record);
}

void Diagnostics::sample(const WifiManager& wifi,
                         const SensorManager& sensors, uint32_t intervalMs,
                         EventLog& log, const GpioManager& gpio) {
  const uint32_t tick = millis();
  if (tick - lastPollMs_ < 1000) return;
  lastPollMs_ = tick;
  const time_t clock = time(nullptr);
  if (clock < static_cast<time_t>(kMinimumValidEpoch)) return;
  const uint32_t now = static_cast<uint32_t>(clock);
  if (lastSample_ && now - lastSample_ < 60) return;
  lastSample_ = now;
  Reading& p = recent_[next_];
  const auto modules = gpio.sample();
  modules_[next_] = modules;
  next_ = (next_ + 1) % kMinutes;
  p.epoch = now;
  p.uptime = uptimeSeconds();
  p.heap = ESP.getFreeHeap();
  p.block = ESP.getMaxFreeBlockSize();
  p.stack = ESP.getFreeContStack();
  p.drops = wifi.disconnects();
  p.errors = sensors.errors() > UINT16_MAX ? UINT16_MAX : sensors.errors();
  p.rssi = WiFi.status() == WL_CONNECTED ? WiFi.RSSI() : 0;
  p.fragmentation = ESP.getHeapFragmentation();
  const uint32_t bucket = now / kArchiveStep;
  if (bucket != archivedBucket_) {
    const auto climate = sensors.snapshot(intervalMs);
    char text[64], light[19];
    if (modules.light) snprintf_P(light, sizeof(light), PSTR("A0 %d / %d%%"), gpio.rawLight(), modules.light - 1);
    else strcpy(light, "A0 OFF");
    if (climate.valid && !climate.stale) {
      snprintf_P(text, sizeof(text), PSTR("%.1f °C | %.1f%% | %s | Wi-Fi %d"), climate.temperature,
                 climate.humidity, light, p.rssi);
    } else {
      snprintf_P(text, sizeof(text), PSTR("DHT11 — | %s | Wi-Fi %d"), light, p.rssi);
    }
    log.add(LogLevel::Info, text);
  }
  if (!archiveReady_) { archivedBucket_ = bucket; return; }
  if (bucket == archivedBucket_) return;
  const Record record{p, resetReason(), modules, {}};
  if (!append(record)) {
    archiveReady_ = false;
    log.add(LogLevel::Error, "Diagnostic archive write failed");
    return;
  }
  archivedBucket_ = bucket;
}

void Diagnostics::sendHistory(ESP8266WebServer& server) const {
  const uint32_t now = static_cast<uint32_t>(time(nullptr));
  const long requested = server.arg("seconds").toInt();
  const uint32_t range = requested == 3600 ? 3600 : requested == 7 * kDay ? 7 * kDay : kDay;
  const bool modules = server.arg("modules") == "1";
  const uint32_t start = now >= kMinimumValidEpoch ? now - range : kMinimumValidEpoch;
  constexpr size_t capacity = 1152;
  std::unique_ptr<char[]> chunk(new (std::nothrow) char[capacity]);
  if (!chunk) {
    server.send(503, F("application/json"), F("{\"message\":\"Not enough memory\"}"));
    return;
  }
  server.setContentLength(CONTENT_LENGTH_UNKNOWN);
  server.sendHeader(F("Cache-Control"), F("no-store"));
  server.send(200, F("application/json; charset=utf-8"), "");
  size_t used = snprintf_P(chunk.get(), capacity,
      PSTR("{\"archiveReady\":%s,\"sampled\":%lu,\"points\":["), archiveReady_ ? "true" : "false", lastSample_);
  bool first = true;
  const auto writePoint = [&](const Reading& p, uint32_t reason, const GpioManager::Sample& sample) {
    if (p.epoch < start || p.epoch > now) return;
    if (modules && !sample.light) return;
    if (!first) chunk[used++] = ',';
    first = false;
    if (modules) {
      used += snprintf_P(chunk.get() + used, capacity - used, PSTR("[%lu,%lu,%d,%u]"),
                         p.epoch, p.uptime, int(sample.light) - 1, sample.threshold);
    } else {
      used += snprintf_P(chunk.get() + used, capacity - used,
          PSTR("[%lu,%lu,%u,%u,%u,%d,%u,%u,%u,%lu,%d,%u]"), p.epoch, p.uptime,
          p.heap, p.block, p.stack, p.rssi, p.fragmentation, p.drops, p.errors, reason,
          int(sample.light) - 1, sample.threshold);
    }
    if (used > capacity - 112) {
      server.sendContent(chunk.get(), used);
      used = 0;
      yield();
    }
  };
  // Each archived minute also lives in the RAM ring during the first hour.
  // Omit that copy to keep downloads ordered and unique for all clients.
  const uint32_t oldest = recent_[next_].epoch ? recent_[next_].epoch : recent_[0].epoch;
  if (archiveReady_ && now >= kMinimumValidEpoch) {
    for (uint32_t day = start / kDay; day <= now / kDay; ++day) {
      char path[24];
      filenameFor(day, path);
      File in = LittleFS.open(path, "r");
      Record r{};
      while (in && in.read(reinterpret_cast<uint8_t*>(&r), sizeof(r)) == sizeof(r)) {
        if (r.value.epoch / kDay != day || (oldest && r.value.epoch >= oldest)) continue;
        writePoint(r.value, r.reason, r.modules);
      }
      yield();
    }
  }
  const uint32_t reason = resetReason();
  for (uint8_t i = 0; i < kMinutes; ++i) {
    const uint8_t index = (next_ + i) % kMinutes;
    writePoint(recent_[index], reason, modules_[index]);
  }
  chunk[used++] = ']';
  chunk[used++] = '}';
  server.sendContent(chunk.get(), used);
  server.sendContent("");
}

}  // namespace app
