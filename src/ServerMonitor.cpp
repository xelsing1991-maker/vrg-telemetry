#include "ServerMonitor.h"

#include <ESP8266Ping.h>
#include <ESP8266WiFi.h>
#include <cstring>

namespace app {
namespace {

void copyText(char* destination, size_t size, const char* source) {
  strncpy(destination, source ? source : "", size - 1);
  destination[size - 1] = '\0';
}

bool validToken(const char* value, size_t maxLength) {
  if (!value || !value[0] || strlen(value) >= maxLength) return false;
  for (const char* p = value; *p; ++p) {
    const uint8_t c = static_cast<uint8_t>(*p);
    if (c < 0x20 || c == '"' || c == '\\') return false;
  }
  return true;
}

}  // namespace

ServerMonitor::ServerMonitor(EventLog& log) : log_(log) {}

void ServerMonitor::begin(const DeviceSettings& settings) {
  syncConfiguration(settings);
  log_.add(LogLevel::Info, "VPN server ICMP monitor initialized");
}

void ServerMonitor::syncConfiguration(const DeviceSettings& settings) {
  configuredCount_ = settings.serverCount;
  for (auto& state : states_) {
    state = ServerPingState{};
  }
  memset(history_, 0, sizeof(history_));
  memset(historyCount_, 0, sizeof(historyCount_));
  memset(historyNext_, 0, sizeof(historyNext_));
  memset(failureStreak_, 0, sizeof(failureStreak_));
  pingIndex_ = 0;
  lastStepMs_ = 0;
}

void ServerMonitor::loop(const DeviceSettings& settings) {
  if (WiFi.status() != WL_CONNECTED || !settings.serverCount) return;
  if (pingIndex_ >= settings.serverCount) pingIndex_ = 0;
  if (lastStepMs_ && millis() - lastStepMs_ < settings.serverPingStepMs) return;
  lastStepMs_ = millis();

  IPAddress target;
  ServerPingState& current = states_[pingIndex_];
  const bool wasChecked = current.checked;
  const bool wasReachable = current.reachable;
  const uint16_t previousAverageMs = current.averageMs;
  current.checked = true;
  current.replies = 0;
  current.attempts = 3;
  uint32_t totalMs = 0;
  if (target.fromString(settings.servers[pingIndex_].host)) {
    for (uint8_t attempt = 0; attempt < current.attempts; ++attempt) {
      if (Ping.ping(target, 1)) {
        ++current.replies;
        totalMs += static_cast<uint32_t>(Ping.averageTime());
      }
      yield();
    }
  }
  // A series is valid with at least two replies. A previously available node
  // becomes unavailable only after two failed series in a row.
  const bool seriesReachable = current.replies >= 2;
  if (seriesReachable) {
    failureStreak_[pingIndex_] = 0;
    current.reachable = true;
    current.degraded = false;
    current.averageMs = static_cast<uint16_t>(totalMs / current.replies);
  } else {
    if (failureStreak_[pingIndex_] < 255) ++failureStreak_[pingIndex_];
    current.degraded = wasReachable && failureStreak_[pingIndex_] < 2;
    current.reachable = current.degraded;
    current.averageMs = current.degraded ? previousAverageMs : 0;
  }
  current.checkedAtMs = millis();

  ServerPingPoint& point = history_[pingIndex_][historyNext_[pingIndex_]];
  point.uptimeSeconds = current.checkedAtMs / 1000UL;
  point.milliseconds = current.averageMs;
  point.reachable = seriesReachable ? 1 : 0;
  historyNext_[pingIndex_] =
      (historyNext_[pingIndex_] + 1) % kServerHistoryCapacity;
  if (historyCount_[pingIndex_] < kServerHistoryCapacity) {
    ++historyCount_[pingIndex_];
  }

  if (wasChecked && wasReachable != current.reachable) {
    char message[64];
    snprintf(message, sizeof(message), "%s: ICMP %s",
             settings.servers[pingIndex_].name,
             current.reachable ? "restored" : "unreachable");
    log_.add(current.reachable ? LogLevel::Info : LogLevel::Warning, message);
  }
  pingIndex_ = (pingIndex_ + 1) % settings.serverCount;
}

const ServerPingState& ServerMonitor::state(uint8_t index) const {
  static const ServerPingState empty{};
  return index < configuredCount_ ? states_[index] : empty;
}

uint8_t ServerMonitor::historySize(uint8_t index) const {
  return index < configuredCount_ ? historyCount_[index] : 0;
}

const ServerPingPoint& ServerMonitor::historyAtChronological(
    uint8_t serverIndex, uint8_t pointIndex) const {
  static const ServerPingPoint empty{};
  if (serverIndex >= configuredCount_ || pointIndex >= historyCount_[serverIndex]) {
    return empty;
  }
  const uint8_t start = historyCount_[serverIndex] == kServerHistoryCapacity
                            ? historyNext_[serverIndex]
                            : 0;
  return history_[serverIndex][(start + pointIndex) % kServerHistoryCapacity];
}

bool ServerMonitor::add(DeviceSettings& settings, const char* name,
                        const char* host, const char* protocol,
                        const char*& error) {
  if (settings.serverCount >= kMaxServers) {
    error = "Server limit reached";
    return false;
  }
  IPAddress address;
  if (!validToken(name, 24) ||
      !validToken(protocol, 12) ||
      !host || !address.fromString(host)) {
    error = "Invalid name, IPv4, or protocol";
    return false;
  }
  for (uint8_t i = 0; i < settings.serverCount; ++i) {
    if (!strcmp(settings.servers[i].host, host) &&
        !strcmp(settings.servers[i].protocol, protocol)) {
      error = "Server and protocol already exist";
      return false;
    }
  }
  StoredServer& item = settings.servers[settings.serverCount++];
  memset(&item, 0, sizeof(item));
  copyText(item.name, sizeof(item.name), name);
  copyText(item.host, sizeof(item.host), host);
  copyText(item.protocol, sizeof(item.protocol), protocol);
  error = nullptr;
  return true;
}

bool ServerMonitor::remove(DeviceSettings& settings, uint8_t index,
                           const char*& error) {
  if (index >= settings.serverCount) {
    error = "Invalid server index";
    return false;
  }
  for (uint8_t i = index; i + 1 < settings.serverCount; ++i) {
    settings.servers[i] = settings.servers[i + 1];
  }
  --settings.serverCount;
  memset(&settings.servers[settings.serverCount], 0, sizeof(StoredServer));
  error = nullptr;
  return true;
}

}  // namespace app
