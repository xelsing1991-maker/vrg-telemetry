#include "EventLog.h"

#include <cstring>

namespace app {

void EventLog::add(LogLevel level, const char* message) {
  EventEntry& entry = entries_[next_];
  entry.uptimeSeconds = millis() / 1000UL;
  entry.level = level;
  strncpy(entry.message, message ? message : "", sizeof(entry.message) - 1);
  entry.message[sizeof(entry.message) - 1] = '\0';
  next_ = (next_ + 1) % kLogCapacity;
  if (count_ < kLogCapacity) ++count_;
}

uint8_t EventLog::size() const { return count_; }

const EventEntry& EventLog::atChronological(uint8_t index) const {
  const uint8_t start = count_ == kLogCapacity ? next_ : 0;
  return entries_[(start + index) % kLogCapacity];
}

}  // namespace app
