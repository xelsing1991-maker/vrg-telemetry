#pragma once

#include "EventLog.h"
#include <ping.h>

namespace app {

// UTC seconds. Gaps between records mean that the ESP was not observing the PC.
struct PcPeriod {
  uint32_t start;
  uint32_t end;
  uint32_t online;
};

class PcMonitor {
 public:
  explicit PcMonitor(EventLog& log) : log_(log) {}
  void loop(const char* host);
  static constexpr char kPath[] = "/pc-history.bin";
  static constexpr uint16_t kCapacity = 256;
  static constexpr uint32_t kIntervalMs = 15000;
  void setFilesystemReady(bool ready);
  void disconnected();
  bool due(uint32_t now) const;
  void record(bool replied, uint16_t latency);
  void checkpoint();
  bool checked() const { return checked_; }
  bool online() const { return online_; }
  bool historyReady() const { return historyReady_; }
  uint16_t latency() const { return latency_; }
  uint32_t ageMs() const { return millis() - lastProbeMs_; }
  uint32_t since() const { return current_.start; }
  uint32_t revision() const { return revision_; }
  static bool valid(const PcPeriod& p);

 private:
  static void receivePing(void* option, void* response);
  static void completePing(void* option, void*);
  ping_option options_{};
  uint16_t responseMs_ = 0;
  bool replied_ = false;
  bool pending_ = false;
  bool discard_ = false;
  volatile bool complete_ = false;
  void closePeriod();
  EventLog& log_;
  PcPeriod current_{};
  uint32_t lastProbeMs_ = 0;
  uint32_t lastSaved_ = 0;
  uint32_t revision_ = 0;
  uint16_t slot_ = 0;
  uint16_t latency_ = 0;
  bool checked_ = false;
  bool online_ = false;
  bool retry_ = false;
  bool historyReady_ = false;
};

}  // namespace app
