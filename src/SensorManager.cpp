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
  const uint32_t uptimeSeconds = millis() / 1000UL;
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

  const uint32_t bucket = static_cast<uint32_t>(currentTime) / kPersistentHistoryStepSeconds;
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
      appendPersistentPoint(point);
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

  const uint16_t keep = persistentHistoryCount_ < kPersistentHistoryCapacity
                            ? persistentHistoryCount_
                            : kPersistentHistoryCapacity;
  const size_t offset = static_cast<size_t>(persistentHistoryCount_ - keep) *
                        sizeof(PersistentHistoryPoint);
  if (!source.seek(offset, SeekSet)) {
    source.close();
    target.close();
    LittleFS.remove(kSensorHistoryTempPath);
    return false;
  }
  uint8_t buffer[128];
  bool ok = true;
  while (source.available()) {
    const size_t read = source.read(buffer, sizeof(buffer));
    if (!read) break;
    if (target.write(buffer, read) != read) {
      ok = false;
      break;
    }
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
  log_.add(LogLevel::Info, "DHT history compacted to 30 days");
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
