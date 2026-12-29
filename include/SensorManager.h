#pragma once

#include <DHT.h>
#include "AppTypes.h"
#include "EventLog.h"

namespace app {

class SensorManager {
 public:
  explicit SensorManager(EventLog& log);
  void begin();
  void setFilesystemReady(bool ready);
  void loop(uint32_t intervalMs);
  SensorSnapshot snapshot(uint32_t intervalMs) const;
  uint16_t historySize() const;
  const HistoryPoint& historyAtChronological(uint16_t index) const;
  bool persistentHistoryReady() const;
  uint16_t persistentHistorySize() const;
  uint32_t errors() const { return errors_; }

 private:
  void readSensor();
  void recordLiveHistory(float temperature, float humidity);
  void recordPersistentHistory(float temperature, float humidity);
  bool appendPersistentPoint(const PersistentHistoryPoint& point);
  bool compactPersistentHistory();
  void updateStats();

  DHT dht_{kDhtPin, DHT11};
  EventLog& log_;
  HistoryPoint history_[kHistoryCapacity]{};
  uint16_t count_ = 0;
  uint16_t next_ = 0;
  uint32_t lastHistoryBucket_ = UINT32_MAX;
  bool persistentHistoryReady_ = false;
  uint16_t persistentHistoryCount_ = 0;
  uint32_t oldestEpoch_ = 0;
  uint32_t persistentBucket_ = 0;
  int32_t persistentTemperatureSum10_ = 0;
  uint32_t persistentHumiditySum10_ = 0;
  uint16_t persistentSampleCount_ = 0;
  uint32_t lastAttemptMs_ = 0;
  uint32_t lastValidMs_ = 0;
  uint32_t validReads_ = 0;
  uint32_t errors_ = 0;
  float lastTemperature_ = NAN;
  float lastHumidity_ = NAN;
  float minTemperature_ = NAN;
  float maxTemperature_ = NAN;
  float avgTemperature_ = NAN;
  float minHumidity_ = NAN;
  float maxHumidity_ = NAN;
  float avgHumidity_ = NAN;
};

}  // namespace app
