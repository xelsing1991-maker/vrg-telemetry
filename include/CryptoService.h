#pragma once

#include "AppTypes.h"
#include "EventLog.h"

namespace app {

constexpr uint8_t kMarketAssetCount = 14;

class CryptoService {
 public:
  explicit CryptoService(EventLog& log);
  void syncConfiguration(const DeviceSettings& settings);
  void loop(const DeviceSettings& settings);
  bool requestRefresh();
  bool refreshing() const;
  uint8_t progress() const;
  uint8_t succeeded() const;
  uint8_t failed() const;
  uint32_t lastCompletedMs() const;
  uint8_t count() const;
  const CryptoQuote& at(uint8_t index) const;

 private:
  bool fetchSpotBatch();
  bool fetchBinance(CryptoQuote& quote);
  bool applyPrice(CryptoQuote& quote, const char* price);
  void setError(CryptoQuote& quote, const char* message);
  void finishRefresh();

  EventLog& log_;
  CryptoQuote quotes_[kMarketAssetCount]{};
  uint8_t count_ = kMarketAssetCount;
  uint8_t next_ = 0;
  uint32_t lastStepMs_ = 0;
  uint32_t lastCompletedMs_ = 0;
  uint8_t succeeded_ = 0;
  uint8_t failed_ = 0;
  bool refreshing_ = false;
};

}  // namespace app
