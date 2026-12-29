#include "PcMonitor.h"

#include <ESP8266WiFi.h>
#include <LittleFS.h>
#include <time.h>

namespace app {

bool PcMonitor::valid(const PcPeriod& p) {
  return p.start >= kMinimumValidEpoch && p.end >= p.start && p.online <= 1;
}

void PcMonitor::setFilesystemReady(bool ready) {
  historyReady_ = ready;
  if (!ready) return;
  slot_ = 0;
  revision_ = lastSaved_ = 0;
  if (!LittleFS.exists(kPath)) return;
  File file = LittleFS.open(kPath, "r");
  if (!file || file.size() % sizeof(PcPeriod) || file.size() > kCapacity * sizeof(PcPeriod)) {
    historyReady_ = false;
    log_.add(LogLevel::Error, "PC history unavailable");
    return;
  }
  PcPeriod p;
  for (uint16_t i = 0; file.read(reinterpret_cast<uint8_t*>(&p), sizeof(p)) == sizeof(p); ++i) {
    if (valid(p) && p.end >= revision_) {
      revision_ = p.end;
      slot_ = (i + 1) % kCapacity;
    }
  }
}

void PcMonitor::checkpoint() {
  if (!historyReady_ || !current_.start || current_.end == lastSaved_) return;
  File file = LittleFS.open(kPath, LittleFS.exists(kPath) ? "r+" : "w");
  if (!file || !file.seek(slot_ * sizeof(PcPeriod), SeekSet) ||
      file.write(reinterpret_cast<const uint8_t*>(&current_), sizeof(current_)) != sizeof(current_)) {
    historyReady_ = false;
    log_.add(LogLevel::Error, "PC history write failed");
    return;
  }
  lastSaved_ = current_.end;
}

void PcMonitor::closePeriod() {
  if (!current_.start) return;
  checkpoint();
  if (historyReady_) {
    revision_ = current_.end;
    slot_ = (slot_ + 1) % kCapacity;
  }
  current_ = {};
  lastSaved_ = 0;
}

// The SDK retains the options object until the completion callback.
void PcMonitor::receivePing(void* option, void* response) {
  auto& pc = *static_cast<PcMonitor*>(static_cast<ping_option*>(option)->reverse);
  const auto& result = *static_cast<ping_resp*>(response);
  if (result.ping_err != -1) {
    pc.replied_ = true;
    pc.responseMs_ = result.resp_time;
  }
}

void PcMonitor::completePing(void* option, void*) {
  static_cast<PcMonitor*>(static_cast<ping_option*>(option)->reverse)->complete_ = true;
}

void PcMonitor::loop(const char* host) {
  const bool connected = host[0] && WiFi.status() == WL_CONNECTED;
  if (!connected) disconnected();
  if (pending_) {
    if (!complete_) return;
    pending_ = false;
    if (!discard_) record(replied_, responseMs_);
    return;
  }
  if (!connected || !due(millis()) || ESP.getFreeHeap() < 4096) return;
  IPAddress address;
  if (!address.fromString(host)) return;
  options_ = {};
  options_.ip = address;
  options_.count = 1;
  options_.coarse_time = 1;
  options_.reverse = this;
  options_.recv_function = receivePing;
  options_.sent_function = completePing;
  complete_ = replied_ = discard_ = false;
  responseMs_ = 0;
  pending_ = ping_start(&options_);
}

void PcMonitor::disconnected() {
  if (pending_) discard_ = true;
  closePeriod();
  checked_ = retry_ = false;
}

bool PcMonitor::due(uint32_t now) const {
  return !checked_ || retry_ || now - lastProbeMs_ >= kIntervalMs;
}

void PcMonitor::record(bool replied, uint16_t latency) {
  // Confirm a lost packet immediately, without delaying the next regular check.
  if (!replied && (!checked_ || online_) && !retry_) {
    retry_ = true;
    return;
  }
  retry_ = false;
  lastProbeMs_ = millis();
  latency_ = latency;
  checked_ = true;
  online_ = replied;
  const time_t clock = time(nullptr);
  if (clock < static_cast<time_t>(kMinimumValidEpoch)) return;
  const uint32_t now = static_cast<uint32_t>(clock);
  // Do not attribute an unobserved Wi-Fi outage or clock jump to either state.
  if (current_.start && (now < current_.end || now - current_.end > 60)) closePeriod();
  if (current_.start && current_.online != replied) {
    current_.end = now;
    closePeriod();
  }
  if (!current_.start) current_ = {now, now, replied};
  current_.end = now;
  // Reuse the active slot. Only transitions and 15-minute checkpoints touch flash.
  if (now - (lastSaved_ ? lastSaved_ : current_.start) >= 900) checkpoint();
}

}  // namespace app
