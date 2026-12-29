#include "SensorManager.h"

#include <LittleFS.h>
#include <cmath>
#include <time.h>

namespace app {

SensorManager::SensorManager(EventLog& log) : log_(log) {}

void SensorManager::begin() {
  dht_.begin();
  log_.add(LogLevel::Info, "DHT11 initialized on D7 / GPIO13");
}

void SensorManager::setFilesystemReady(bool ready) {
  persistentHistoryReady_ = false;
  persistentHistoryCount_ = 0;
  oldestEpoch_ = 0;
  if (!ready) return;

  File file = LittleFS.open(kSensorHistoryPath, "r");
  if (!file) {
    file = LittleFS.open(kSensorHistoryPath, "w");
    if (!file) {
      log_.add(LogLevel::Error, "DHT history file could not be created");
      return;
    }
  }
  const size_t size = file.size();
  PersistentHistoryPoint oldest{};
  if (size >= sizeof(oldest) && file.read(reinterpret_cast<uint8_t*>(&oldest), sizeof(oldest)) == sizeof(oldest))
    oldestEpoch_ = oldest.epochSeconds;
  file.close();
  if (size % sizeof(PersistentHistoryPoint) != 0) {
    log_.add(LogLevel::Error, "DHT history file has invalid size");
    return;
  }
  const size_t points = size / sizeof(PersistentHistoryPoint);
  if (points > UINT16_MAX) {
    log_.add(LogLevel::Error, "DHT history file is too large");
    return;
  }
  persistentHistoryCount_ = static_cast<uint16_t>(points);
  persistentHistoryReady_ = true;
  log_.add(LogLevel::Info, "Persistent DHT history ready");
}

void SensorManager::loop(uint32_t intervalMs) {
  const uint32_t now = millis();
  if (lastAttemptMs_ == 0 || now - lastAttemptMs_ >= intervalMs) {
    lastAttemptMs_ = now;
    readSensor();
  }
}

void SensorManager::readSensor() {
  const float humidity = dht_.readHumidity();
  const float temperature = dht_.readTemperature();
  if (isnan(humidity) || isnan(temperature) || humidity < 0.0F || humidity > 100.0F ||
      temperature < -40.0F || temperature > 80.0F) {
    ++errors_;
    log_.add(LogLevel::Error, "DHT11 read failed; last valid value retained");
    return;
  }

  lastTemperature_ = temperature;
  lastHumidity_ = humidity;
  lastValidMs_ = millis();
  ++validReads_;
  recordLiveHistory(temperature, humidity);
  recordPersistentHistory(temperature, humidity);
}

void SensorManager::recordLiveHistory(float temperature, float humidity) {
  const uint32_t uptimeSeconds = app::uptimeSeconds();
  const uint32_t bucket = uptimeSeconds / kLiveHistoryStepSeconds;
  if (count_ && bucket == lastHistoryBucket_) return;

  lastHistoryBucket_ = bucket;
  HistoryPoint& point = history_[next_];
  point.temperature10 = static_cast<int16_t>(lroundf(temperature * 10.0F));
  point.humidity10 = static_cast<uint16_t>(lroundf(humidity * 10.0F));
  point.uptimeSeconds = uptimeSeconds;
  next_ = (next_ + 1) % kHistoryCapacity;
  if (count_ < kHistoryCapacity) ++count_;
  updateStats();
}

void SensorManager::recordPersistentHistory(float temperature, float humidity) {
  if (!persistentHistoryReady_) return;
  const time_t currentTime = time(nullptr);
  if (currentTime < static_cast<time_t>(kMinimumValidEpoch)) return;

  const uint32_t now = static_cast<uint32_t>(currentTime);
  if (oldestEpoch_ && oldestEpoch_ < now - kArchiveWindow && !compactPersistentHistory()) {
    persistentHistoryReady_ = false;
    log_.add(LogLevel::Error, "DHT history compaction failed");
    return;
  }
  const uint32_t bucket = now / kPersistentHistoryStepSeconds;
  if (!persistentBucket_) persistentBucket_ = bucket;
  if (bucket < persistentBucket_) {
    persistentBucket_ = bucket;
    persistentTemperatureSum10_ = 0;
    persistentHumiditySum10_ = 0;
    persistentSampleCount_ = 0;
  } else if (bucket > persistentBucket_) {
    if (persistentSampleCount_) {
      PersistentHistoryPoint point{};
      point.epochSeconds = persistentBucket_ * kPersistentHistoryStepSeconds +
                           kPersistentHistoryStepSeconds / 2UL;
      point.temperature10 = static_cast<int16_t>(
          lroundf(static_cast<float>(persistentTemperatureSum10_) / persistentSampleCount_));
      point.humidity10 = static_cast<uint16_t>(
          lroundf(static_cast<float>(persistentHumiditySum10_) / persistentSampleCount_));
      if (point.epochSeconds >= now - kArchiveWindow) appendPersistentPoint(point);
    }
    persistentBucket_ = bucket;
    persistentTemperatureSum10_ = 0;
    persistentHumiditySum10_ = 0;
    persistentSampleCount_ = 0;
  }

  persistentTemperatureSum10_ += static_cast<int16_t>(lroundf(temperature * 10.0F));
  persistentHumiditySum10_ += static_cast<uint16_t>(lroundf(humidity * 10.0F));
  ++persistentSampleCount_;
}

bool SensorManager::appendPersistentPoint(const PersistentHistoryPoint& point) {
  if (persistentHistoryCount_ >= kPersistentHistoryFileCapacity &&
      !compactPersistentHistory()) {
    persistentHistoryReady_ = false;
    log_.add(LogLevel::Error, "DHT history compaction failed");
    return false;
  }
  File file = LittleFS.open(kSensorHistoryPath, "a");
  if (!file) {
    log_.add(LogLevel::Error, "DHT history file could not be opened");
    return false;
  }
  const size_t written = file.write(reinterpret_cast<const uint8_t*>(&point), sizeof(point));
  file.close();
  if (written != sizeof(point)) {
    log_.add(LogLevel::Error, "DHT history point could not be saved");
    return false;
  }
  ++persistentHistoryCount_;
  if (!oldestEpoch_) oldestEpoch_ = point.epochSeconds;
  return true;
}

bool SensorManager::compactPersistentHistory() {
  File source = LittleFS.open(kSensorHistoryPath, "r");
  if (!source) return false;
  LittleFS.remove(kSensorHistoryTempPath);
  File target = LittleFS.open(kSensorHistoryTempPath, "w");
  if (!target) {
    source.close();
    return false;
  }

  // Keep a day of headroom to avoid rewriting the file on every sample.
  const uint32_t from = static_cast<uint32_t>(time(nullptr)) - kArchiveWindow + 86400UL;
  uint16_t keep = 0;
  uint32_t first = 0;
  PersistentHistoryPoint buffer[16];
  bool ok = true;
  while (source.available()) {
    const int bytes = source.read(reinterpret_cast<uint8_t*>(buffer), sizeof(buffer));
    if (bytes <= 0 || bytes % sizeof(PersistentHistoryPoint)) { ok = false; break; }
    size_t count = 0;
    for (size_t i = 0; i < size_t(bytes) / sizeof(PersistentHistoryPoint); ++i) {
      if (buffer[i].epochSeconds < from) continue;
      if (!first) first = buffer[i].epochSeconds;
      buffer[count++] = buffer[i];
    }
    const size_t length = count * sizeof(PersistentHistoryPoint);
    if (length && target.write(reinterpret_cast<uint8_t*>(buffer), length) != length) {
      ok = false;
      break;
    }
    keep += count;
    yield();
  }
  source.close();
  target.close();
  if (!ok) {
    LittleFS.remove(kSensorHistoryTempPath);
    return false;
  }

  LittleFS.remove(kSensorHistoryBackupPath);
  if (!LittleFS.rename(kSensorHistoryPath, kSensorHistoryBackupPath)) return false;
  if (!LittleFS.rename(kSensorHistoryTempPath, kSensorHistoryPath)) {
    LittleFS.rename(kSensorHistoryBackupPath, kSensorHistoryPath);
    return false;
  }
  LittleFS.remove(kSensorHistoryBackupPath);
  persistentHistoryCount_ = keep;
  oldestEpoch_ = first;
  log_.add(LogLevel::Info, "DHT history compacted");
  return true;
}

void SensorManager::updateStats() {
  if (!count_) return;
  float tempSum = 0.0F;
  float humiditySum = 0.0F;
  minTemperature_ = 1000.0F;
  maxTemperature_ = -1000.0F;
  minHumidity_ = 1000.0F;
  maxHumidity_ = -1000.0F;
  for (uint16_t i = 0; i < count_; ++i) {
    const HistoryPoint& point = historyAtChronological(i);
    const float temperature = point.temperature10 / 10.0F;
    const float humidity = point.humidity10 / 10.0F;
    tempSum += temperature;
    humiditySum += humidity;
    if (temperature < minTemperature_) minTemperature_ = temperature;
    if (temperature > maxTemperature_) maxTemperature_ = temperature;
    if (humidity < minHumidity_) minHumidity_ = humidity;
    if (humidity > maxHumidity_) maxHumidity_ = humidity;
  }
  avgTemperature_ = tempSum / count_;
  avgHumidity_ = humiditySum / count_;
}

SensorSnapshot SensorManager::snapshot(uint32_t intervalMs) const {
  SensorSnapshot value;
  value.valid = validReads_ > 0;
  value.stale = !value.valid || millis() - lastValidMs_ > intervalMs * 2UL;
  value.temperature = lastTemperature_;
  value.humidity = lastHumidity_;
  value.minTemperature = minTemperature_;
  value.maxTemperature = maxTemperature_;
  value.avgTemperature = avgTemperature_;
  value.minHumidity = minHumidity_;
  value.maxHumidity = maxHumidity_;
  value.avgHumidity = avgHumidity_;
  value.lastReadMs = lastValidMs_;
  value.validReads = validReads_;
  value.errors = errors_;
  return value;
}

uint16_t SensorManager::historySize() const { return count_; }

const HistoryPoint& SensorManager::historyAtChronological(uint16_t index) const {
  const uint16_t start = count_ == kHistoryCapacity ? next_ : 0;
  return history_[(start + index) % kHistoryCapacity];
}

bool SensorManager::persistentHistoryReady() const { return persistentHistoryReady_; }

uint16_t SensorManager::persistentHistorySize() const { return persistentHistoryCount_; }

}  // namespace app
