#pragma once

#include "AppTypes.h"

namespace app {

class EventLog {
 public:
  void add(LogLevel level, const char* message);
  uint8_t size() const;
  const EventEntry& atChronological(uint8_t index) const;

 private:
  EventEntry entries_[kLogCapacity]{};
  uint8_t count_ = 0;
  uint8_t next_ = 0;
};

}  // namespace app

