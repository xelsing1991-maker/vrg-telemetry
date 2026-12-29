#include "WebApp.h"
#include "DashboardAssets.h"

#include <ArduinoJson.h>
#include <ESP8266WiFi.h>
#include <LittleFS.h>
#include <Updater.h>
#include <flash_hal.h>
#include <cmath>
#include <memory>
#include <new>
#include <time.h>

namespace app {
namespace {

const uint8_t kVisiblePins[] = {16, 5, 4, 0, 2, 14, 12, 13, 15, 3, 1};

void addModules(JsonDocument& doc, const GpioManager& gpio) {
  const auto& config = gpio.light();
  const auto reading = gpio.sample();
  doc["lightSource"] = config.enabled ? "A0" : "off";
  doc["threshold"] = config.threshold;
  doc["percent"] = nullptr;
  doc["lit"] = nullptr;
  if (reading.light) {
    doc["percent"] = reading.light - 1;
    doc["lit"] = gpio.isLit();
    doc["raw"] = gpio.rawLight();
  }
}

const char* levelName(LogLevel level) {
  switch (level) {
    case LogLevel::Warning: return "warning";
    case LogLevel::Error: return "error";
    default: return "info";
  }
}

void copyText(char* destination, size_t size, const char* value) {
  if (!size) return;
  strncpy(destination, value ? value : "", size - 1);
  destination[size - 1] = '\0';
}

void noMemory(ESP8266WebServer& server) {
  server.send(503, F("application/json"), F("{\"message\":\"Not enough memory\"}"));
}

void sendJson(ESP8266WebServer& server, int code, const JsonDocument& doc) {
  if (doc.overflowed()) return noMemory(server);
  const size_t size = measureJson(doc);
  std::unique_ptr<char[]> payload(new (std::nothrow) char[size + 1]);
  if (!payload || serializeJson(doc, payload.get(), size + 1) != size) return noMemory(server);
  server.sendHeader(F("Cache-Control"), F("no-store"));
  server.send(code, "application/json; charset=utf-8", payload.get(), size);
}

// Stream rows in small chunks to keep heap use predictable.
template <typename FillRow>
void sendRows(ESP8266WebServer& server, JsonDocument& doc, const char* field,
              uint16_t count, FillRow fillRow) {
  constexpr size_t capacity = 1280;
  std::unique_ptr<char[]> chunk(new (std::nothrow) char[capacity]);
  if (!chunk || doc.overflowed()) return noMemory(server);
  size_t used = serializeJson(doc, chunk.get(), capacity);
  if (used < 2 || used + strlen(field) + 6 >= capacity || chunk[used - 1] != '}') return noMemory(server);
  --used;
  const bool needsComma = used > 1;
  used += snprintf(chunk.get() + used, capacity - used, "%s\"%s\":[", needsComma ? "," : "", field);
  server.setContentLength(CONTENT_LENGTH_UNKNOWN);
  server.sendHeader(F("Cache-Control"), F("no-store"));
  server.send(200, F("application/json; charset=utf-8"), "");
  for (uint16_t i = 0; i < count; ++i) {
    fillRow(doc.to<JsonObject>(), i);
    const size_t size = measureJson(doc);
    if (doc.overflowed() || size + 3 > capacity) {
      server.client().stop();
      return;
    }
    if (used + size + 3 > capacity) {
      server.sendContent(chunk.get(), used);
      used = 0;
      yield();
    }
    if (i) chunk[used++] = ',';
    used += serializeJson(doc, chunk.get() + used, capacity - used);
  }
  chunk[used++] = ']';
  chunk[used++] = '}';
  server.sendContent(chunk.get(), used);
  server.sendContent("");
}

template <size_t N, size_t G>
void sendAsset(ESP8266WebServer& server, const char* type, const char* tag,
               const uint8_t (&plain)[N], const uint8_t (&compressed)[G]) {
  const String encoding = server.header(F("Accept-Encoding"));
  const bool gzip = encoding.indexOf("gzip") >= 0 && encoding.indexOf("gzip;q=0") < 0;
  const String etag = String('"') + tag + (gzip ? "-gz\"" : "\"");
  server.sendHeader(F("Vary"), F("Accept-Encoding"));
  server.sendHeader(F("ETag"), etag);
  server.sendHeader(F("Cache-Control"), server.arg("v") == tag
                    ? F("public, max-age=31536000, immutable") : F("no-cache"));
  if (server.header(F("If-None-Match")) == etag) {
    server.send(304, type, "");
    return;
  }
  if (gzip) server.sendHeader(F("Content-Encoding"), F("gzip"));
  server.send_P(200, type, reinterpret_cast<PGM_P>(gzip ? compressed : plain), gzip ? G : N);
}

}  // namespace

WebApp::WebApp(SettingsStore& settings, SensorManager& sensors, CryptoService& crypto,
               EventLog& log, WifiManager& wifi, GpioManager& gpio,
               PcMonitor& pc)
    : settings_(settings), sensors_(sensors), crypto_(crypto), log_(log), wifi_(wifi),
      gpio_(gpio), pc_(pc) {}

bool WebApp::begin() {
  LittleFS.setConfig(LittleFSConfig(false));
  filesystemReady_ = LittleFS.begin();
  sensors_.setFilesystemReady(filesystemReady_);
  pc_.setFilesystemReady(filesystemReady_);
  diagnostics_.setFilesystemReady(filesystemReady_);
  if (filesystemReady_) {
    gpio_.loadLight();
    log_.add(LogLevel::Info, "LittleFS mounted");
  } else {
    log_.add(LogLevel::Error, "LittleFS mount failed");
  }
  server_.collectHeaders("X-Admin-Password", "Accept-Encoding", "If-None-Match");
  configureRoutes();
  server_.begin();
  log_.add(LogLevel::Info, "HTTP dashboard started");
  return filesystemReady_;
}

void WebApp::configureRoutes() {
  server_.on("/", HTTP_GET, [this] { servePage(); });
  server_.on("/app.css", HTTP_GET, [this] {
    sendAsset(server_, "text/css; charset=utf-8", dashboard::cssTag, dashboard::css, dashboard::cssGzip);
  });
  server_.on("/app.js", HTTP_GET, [this] {
    sendAsset(server_, "application/javascript; charset=utf-8", dashboard::jsTag, dashboard::js, dashboard::jsGzip);
  });
  server_.on("/api/system", HTTP_GET, [this] { handleSystem(); });
  server_.on("/api/diagnostics/history", HTTP_GET, [this] {
    diagnostics_.sendHistory(server_);
  });
  server_.on("/api/sensor", HTTP_GET, [this] { handleSensor(); });
  server_.on("/api/history", HTTP_GET, [this] { handleHistory(); });
  server_.on("/api/history.csv", HTTP_GET, [this] { handleCsv(); });
  server_.on("/api/crypto", HTTP_GET, [this] { handleCrypto(); });
  server_.on("/api/crypto/refresh", HTTP_POST, [this] { handleCryptoRefresh(); });
  server_.on("/api/gpio", HTTP_GET, [this] { handleGpio(); });
  server_.on("/api/gpio/light", HTTP_POST, [this] { handleLightSettings(); });
  server_.on("/api/pc", HTTP_GET, [this] { handlePc(); });
  server_.on("/api/wifi/scan", HTTP_GET, [this] { handleWifiScan(); });
  server_.on("/api/wifi/connect", HTTP_POST, [this] { handleWifiConnect(); });
  server_.on("/api/logs", HTTP_GET, [this] { handleLogs(); });
  server_.on("/api/settings", HTTP_GET, [this] { handleSettingsGet(); });
  server_.on("/api/settings", HTTP_POST, [this] { handleSettingsPost(); });
  server_.on("/api/restart", HTTP_POST, [this] { handleRestart(); });
  server_.on("/api/ota/firmware", HTTP_POST, [this] { handleOtaComplete(); },
             [this] { handleOtaUpload(); });
  server_.on("/api/ota/filesystem", HTTP_POST, [this] { handleOtaComplete(); },
             [this] { handleOtaUpload(); });
  server_.onNotFound([this] {
    if (wifi_.accessPointMode()) {
      servePage();
    } else {
      sendMessage(404, "Route not found");
    }
  });
}

void WebApp::servePage() {
  sendAsset(server_, "text/html; charset=utf-8", dashboard::htmlTag, dashboard::html, dashboard::htmlGzip);
}

void WebApp::sendMessage(int code, const char* message) {
  JsonDocument doc;
  doc["message"] = message;
  sendJson(server_, code, doc);
}

void WebApp::handleSystem() {
  FSInfo fsInfo{};
  if (filesystemReady_) LittleFS.info(fsInfo);
  JsonDocument doc;
  doc["app"] = kAppName;
  doc["version"] = kVersion;
  doc["chipId"] = String(ESP.getChipId(), HEX);
  doc["flashBytes"] = ESP.getFlashChipRealSize();
  doc["flashSpeedHz"] = ESP.getFlashChipSpeed();
  doc["cpuMHz"] = ESP.getCpuFreqMHz();
  doc["sdkVersion"] = ESP.getSdkVersion();
  doc["coreVersion"] = ESP.getCoreVersion();
  doc["sketchBytes"] = ESP.getSketchSize();
  doc["freeSketchBytes"] = ESP.getFreeSketchSpace();
  doc["freeHeap"] = ESP.getFreeHeap();
  doc["maxFreeBlock"] = ESP.getMaxFreeBlockSize();
  doc["heapFragmentation"] = ESP.getHeapFragmentation();
  const uint32_t uptime = uptimeSeconds();
  doc["uptimeSeconds"] = uptime;
  doc["resetReason"] = ESP.getResetReason();
  doc["freeStack"] = ESP.getFreeContStack();
  const auto* reset = ESP.getResetInfoPtr();
  if (reset) doc["resetCode"] = reset->reason;
  if (reset && reset->reason == REASON_EXCEPTION_RST) {
    doc["exceptionCause"] = reset->exccause;
    doc["exceptionPc"] = String(reset->epc1, HEX);
  }
  doc["filesystemReady"] = filesystemReady_;
  doc["filesystemUsed"] = fsInfo.usedBytes;
  doc["filesystemTotal"] = fsInfo.totalBytes;
  doc["wifiConnected"] = WiFi.status() == WL_CONNECTED;
  doc["apMode"] = wifi_.accessPointMode();
  doc["apName"] = wifi_.accessPointName();
  doc["ssid"] = WiFi.status() == WL_CONNECTED ? WiFi.SSID() : "";
  doc["ip"] = WiFi.status() == WL_CONNECTED ? WiFi.localIP().toString() : WiFi.softAPIP().toString();
  doc["gateway"] = WiFi.gatewayIP().toString();
  doc["subnet"] = WiFi.subnetMask().toString();
  doc["dns"] = WiFi.dnsIP(0).toString();
  doc["mac"] = WiFi.macAddress();
  doc["rssi"] = WiFi.status() == WL_CONNECTED ? WiFi.RSSI() : 0;
  doc["channel"] = WiFi.channel();
  const time_t now = time(nullptr);
  const bool timeSynchronized = now >= static_cast<time_t>(kMinimumValidEpoch);
  doc["epoch"] = timeSynchronized ? static_cast<uint32_t>(now) : 0;
  doc["timeSynchronized"] = timeSynchronized;
  doc["timeSynchronizedAgeMs"] = wifi_.timeSynchronizedAgeMs();
  doc["bootEpoch"] = timeSynchronized ? static_cast<uint32_t>(now) - uptime : 0;
  doc["firstSyncSeconds"] = wifi_.firstSyncSeconds();
  doc["wifiDrops"] = wifi_.disconnects();
  doc["wifiUptime"] = WiFi.status() == WL_CONNECTED ? uptime - wifi_.connectedSince() : 0;
  doc["diagnosticArchive"] = diagnostics_.archiveReady();
  doc["diagnosticSample"] = diagnostics_.lastSample();
  doc["pcChecked"] = pc_.checked();
  doc["pcOnline"] = pc_.checked() && pc_.online();
  doc["pcSince"] = pc_.since();
  doc["pcHistoryReady"] = pc_.historyReady();
  doc["otaProtected"] = settings_.get().otaEnabled && strlen(settings_.get().otaPassword) >= 8;
  doc["utcOffsetSeconds"] = settings_.get().utcOffsetSeconds;
  doc["historyStorageReady"] = sensors_.persistentHistoryReady();
  doc["historyStoredPoints"] = sensors_.persistentHistorySize();
  doc["darkTheme"] = settings_.get().darkTheme != 0;
  const auto indoor = sensors_.snapshot(settings_.get().sensorIntervalMs);
  if (indoor.valid && !indoor.stale) {
    doc["roomTemperature"] = indoor.temperature;
    doc["roomHumidity"] = indoor.humidity;
  }
  addModules(doc, gpio_);
  doc["pcConfigured"] = settings_.get().pcHost[0] != '\0';
  doc["otaEnabled"] = settings_.get().otaEnabled == 1;
  doc["tlsMarketDataVerified"] = false;
  sendJson(server_, 200, doc);
}

void WebApp::handleSensor() {
  const SensorSnapshot value = sensors_.snapshot(settings_.get().sensorIntervalMs);
  JsonDocument doc;
  doc["valid"] = value.valid;
  doc["stale"] = value.stale;
  if (value.valid) {
    doc["temperature"] = value.temperature;
    doc["humidity"] = value.humidity;
    doc["temperatureMin"] = value.minTemperature;
    doc["temperatureMax"] = value.maxTemperature;
    doc["temperatureAvg"] = value.avgTemperature;
    doc["humidityMin"] = value.minHumidity;
    doc["humidityMax"] = value.maxHumidity;
    doc["humidityAvg"] = value.avgHumidity;
  }
  doc["validReads"] = value.validReads;
  doc["errors"] = value.errors;
  doc["lastReadAgeMs"] = value.lastReadMs ? millis() - value.lastReadMs : 0;
  doc["intervalMs"] = settings_.get().sensorIntervalMs;
  doc["alertTemperatureHigh"] = settings_.get().alertTemperatureHigh;
  doc["alertHumidityHigh"] = settings_.get().alertHumidityHigh;
  addModules(doc, gpio_);
  sendJson(server_, 200, doc);
}

void WebApp::handleHistory() {
  uint32_t requestedSeconds = 24UL * 60UL * 60UL;
  if (server_.hasArg("seconds")) {
    const long parsed = server_.arg("seconds").toInt();
    if (parsed >= 60) requestedSeconds = static_cast<uint32_t>(parsed);
  }
  const uint32_t maximumRange = kArchiveWindow;
  if (requestedSeconds > maximumRange) requestedSeconds = maximumRange;

  const time_t currentTime = time(nullptr);
  const bool timeSynchronized = currentTime >= static_cast<time_t>(kMinimumValidEpoch);
  const uint32_t nowEpoch = timeSynchronized ? static_cast<uint32_t>(currentTime) : 0;
  const bool usePersistent = requestedSeconds > 3UL * 60UL * 60UL &&
                             timeSynchronized && sensors_.persistentHistoryReady();
  const bool limited = requestedSeconds > 3UL * 60UL * 60UL && !usePersistent;
  uint16_t returned = 0;
  uint16_t measured = 0;
  int32_t tempSum = 0, humiditySum = 0;
  int16_t tempMin = 800, tempMax = -400;
  uint16_t humidityMin = 1000, humidityMax = 0;
  // Compute statistics before thinning the graph for long ranges.
  const auto observe = [&](int16_t t, uint16_t h) {
    ++measured;
    tempSum += t;
    humiditySum += h;
    if (t < tempMin) tempMin = t;
    if (t > tempMax) tempMax = t;
    if (h < humidityMin) humidityMin = h;
    if (h > humidityMax) humidityMax = h;
  };
  uint32_t resolutionSeconds = kLiveHistoryStepSeconds;
  String chunk;
  chunk.reserve(640);
  bool first = true;

  server_.setContentLength(CONTENT_LENGTH_UNKNOWN);
  server_.sendHeader(F("Cache-Control"), F("no-store"));
  server_.send(200, F("application/json; charset=utf-8"), "");
  server_.sendContent(F("{\"points\":["));

  const auto flushChunk = [&]() {
    if (!chunk.length()) return;
    server_.sendContent(chunk);
    chunk = "";
    yield();
  };
  const auto appendPoint = [&](uint32_t timestamp, int16_t temperature10,
                               uint16_t humidity10) {
    if (!first) chunk += ',';
    first = false;
    chunk += F("{\"t\":");
    chunk += timestamp;
    chunk += F(",\"temperature\":");
    chunk += String(temperature10 / 10.0F, 1);
    chunk += F(",\"humidity\":");
    chunk += String(humidity10 / 10.0F, 1);
    chunk += '}';
    ++returned;
    if (chunk.length() >= 512) flushChunk();
  };

  if (usePersistent) {
    const uint32_t divisor = static_cast<uint32_t>(kHistoryResponseMaxPoints) *
                             kPersistentHistoryStepSeconds;
    uint16_t stride = static_cast<uint16_t>((requestedSeconds + divisor - 1UL) / divisor);
    if (!stride) stride = 1;
    resolutionSeconds = static_cast<uint32_t>(stride) * kPersistentHistoryStepSeconds;
    const uint32_t fromEpoch = nowEpoch > requestedSeconds ? nowEpoch - requestedSeconds : 0;
    File file = LittleFS.open(kSensorHistoryPath, "r");
    PersistentHistoryPoint point{};
    PersistentHistoryPoint lastEligible{};
    bool hasLastEligible = false;
    uint32_t lastSentEpoch = 0;
    uint16_t eligibleIndex = 0;
    while (file && file.read(reinterpret_cast<uint8_t*>(&point), sizeof(point)) == sizeof(point)) {
      const bool valuesValid = point.temperature10 >= -400 && point.temperature10 <= 800 &&
                               point.humidity10 <= 1000;
      if (!valuesValid || point.epochSeconds < fromEpoch || point.epochSeconds > nowEpoch) continue;
      observe(point.temperature10, point.humidity10);
      lastEligible = point;
      hasLastEligible = true;
      if (eligibleIndex % stride == 0) {
        appendPoint(point.epochSeconds, point.temperature10, point.humidity10);
        lastSentEpoch = point.epochSeconds;
      }
      ++eligibleIndex;
    }
    if (file) file.close();
    if (hasLastEligible && lastEligible.epochSeconds != lastSentEpoch) {
      appendPoint(lastEligible.epochSeconds, lastEligible.temperature10,
                  lastEligible.humidity10);
      lastSentEpoch = lastEligible.epochSeconds;
    }
    const SensorSnapshot current = sensors_.snapshot(settings_.get().sensorIntervalMs);
    const uint32_t readAt = nowEpoch - (millis() - current.lastReadMs) / 1000;
    if (current.valid && !current.stale && readAt >= fromEpoch &&
        (!lastSentEpoch || readAt >= lastSentEpoch + kLiveHistoryStepSeconds)) {
      const auto t = static_cast<int16_t>(lroundf(current.temperature * 10.0F));
      const auto h = static_cast<uint16_t>(lroundf(current.humidity * 10.0F));
      observe(t, h);
      appendPoint(readAt, t, h);
    }
  } else {
    const uint32_t nowUptime = uptimeSeconds();
    for (uint16_t i = 0; i < sensors_.historySize(); ++i) {
      const HistoryPoint& point = sensors_.historyAtChronological(i);
      const uint32_t ageSeconds = nowUptime - point.uptimeSeconds;
      if (ageSeconds > requestedSeconds) continue;
      observe(point.temperature10, point.humidity10);
      const uint32_t timestamp = timeSynchronized && nowEpoch > ageSeconds
                                     ? nowEpoch - ageSeconds
                                     : point.uptimeSeconds;
      appendPoint(timestamp, point.temperature10, point.humidity10);
    }
  }
  flushChunk();

  String metadata;
  metadata.reserve(430);
  metadata += F("],\"returned\":");
  metadata += returned;
  if (measured) {
    metadata += F(",\"measured\":");
    metadata += measured;
    metadata += F(",\"temperatureStats\":[");
    metadata += String(tempMin / 10.0F, 1);
    metadata += ',';
    metadata += String(tempSum / (10.0F * measured), 1);
    metadata += ',';
    metadata += String(tempMax / 10.0F, 1);
    metadata += F("],\"humidityStats\":[");
    metadata += String(humidityMin / 10.0F, 1);
    metadata += ',';
    metadata += String(humiditySum / (10.0F * measured), 1);
    metadata += ',';
    metadata += String(humidityMax / 10.0F, 1);
    metadata += ']';
  }
  metadata += F(",\"storedPoints\":");
  metadata += sensors_.persistentHistorySize();
  metadata += F(",\"capacity\":");
  metadata += usePersistent ? kPersistentHistoryCapacity : kHistoryCapacity;
  metadata += F(",\"rangeSeconds\":");
  metadata += requestedSeconds;
  metadata += F(",\"resolutionSeconds\":");
  metadata += resolutionSeconds;
  metadata += F(",\"retentionSeconds\":");
  metadata += maximumRange;
  metadata += F(",\"persistent\":");
  metadata += usePersistent ? F("true") : F("false");
  metadata += F(",\"limited\":");
  metadata += limited ? F("true") : F("false");
  metadata += F(",\"timeMode\":\"");
  metadata += timeSynchronized ? F("epoch") : F("uptime");
  metadata += F("\"}");
  server_.sendContent(metadata);
  server_.sendContent("");
}

void WebApp::handleCsv() {
  String chunk;
  if (!chunk.reserve(1024)) return noMemory(server_);
  server_.setContentLength(CONTENT_LENGTH_UNKNOWN);
  server_.sendHeader(F("Content-Disposition"), F("attachment; filename=vrg-dht11-history.csv"));
  server_.send(200, F("text/csv; charset=utf-8"), "");
  chunk = F("time_basis,timestamp_seconds,temperature_c,humidity_percent\r\n");
  const auto append = [&](const char* basis, uint32_t t, int16_t temperature, uint16_t humidity) {
    chunk += basis;
    chunk += t;
    chunk += ',';
    chunk += String(temperature / 10.0F, 1);
    chunk += ',';
    chunk += String(humidity / 10.0F, 1);
    chunk += F("\r\n");
    if (chunk.length() >= 960) {
      server_.sendContent(chunk);
      chunk.clear();
      yield();
    }
  };
  bool persistentSent = false;
  const time_t currentTime = time(nullptr);
  if (filesystemReady_ && sensors_.persistentHistoryReady() &&
      currentTime >= static_cast<time_t>(kMinimumValidEpoch)) {
    const uint32_t nowEpoch = static_cast<uint32_t>(currentTime);
    const uint32_t fromEpoch = nowEpoch - kArchiveWindow;
    File file = LittleFS.open(kSensorHistoryPath, "r");
    PersistentHistoryPoint point{};
    while (file && file.read(reinterpret_cast<uint8_t*>(&point), sizeof(point)) == sizeof(point)) {
      if (point.epochSeconds < fromEpoch || point.epochSeconds > nowEpoch ||
          point.temperature10 < -400 || point.temperature10 > 800 || point.humidity10 > 1000) {
        continue;
      }
      append("epoch,", point.epochSeconds, point.temperature10, point.humidity10);
      persistentSent = true;
    }
    if (file) file.close();
  }
  if (!persistentSent) {
    for (uint16_t i = 0; i < sensors_.historySize(); ++i) {
      const HistoryPoint& point = sensors_.historyAtChronological(i);
      append("uptime,", point.uptimeSeconds, point.temperature10, point.humidity10);
    }
  }
  if (chunk.length()) server_.sendContent(chunk);
  server_.sendContent("");
}

void WebApp::handleCrypto() {
  JsonDocument doc;
  doc["manualOnly"] = true;
  doc["refreshing"] = crypto_.refreshing();
  doc["progress"] = crypto_.progress();
  doc["total"] = crypto_.count();
  doc["succeeded"] = crypto_.succeeded();
  doc["failed"] = crypto_.failed();
  doc["lastRefreshAgeMs"] = crypto_.lastCompletedMs() ? millis() - crypto_.lastCompletedMs() : 0;
  doc["tlsVerified"] = false;
  sendRows(server_, doc, "quotes", crypto_.count(), [&](JsonObject item, uint16_t i) {
    const CryptoQuote& value = crypto_.at(i);
    item["provider"] = value.provider;
    item["symbol"] = value.symbol;
    item["quote"] = value.quote;
    item["label"] = value.label;
    item["category"] = value.category;
    item["market"] = value.futures ? "futures" : "spot";
    item["valid"] = value.valid;
    item["attempted"] = value.attempted;
    item["lastAttemptOk"] = value.lastAttemptOk;
    if (value.valid) {
      item["price"] = value.price;
      if (isfinite(value.previousPrice) && value.previousPrice > 0.0F) {
        const float change = value.price - value.previousPrice;
        item["previousPrice"] = value.previousPrice;
        item["change"] = change;
        item["changePercent"] = change / value.previousPrice * 100.0F;
      }
    }
    item["ageMs"] = value.updatedAtMs ? millis() - value.updatedAtMs : 0;
    item["lastAttemptAgeMs"] = value.lastAttemptMs ? millis() - value.lastAttemptMs : 0;
    item["error"] = value.error;
  });
}

void WebApp::handleCryptoRefresh() {
  if (WiFi.status() != WL_CONNECTED) {
    sendMessage(503, "Wi-Fi connection required");
    return;
  }
  if (crypto_.refreshing()) {
    sendMessage(409, "Market refresh already running");
    return;
  }
  if (!crypto_.requestRefresh()) {
    sendMessage(503, "Market refresh could not start");
    return;
  }
  JsonDocument response;
  response["message"] = "Market refresh started";
  response["total"] = crypto_.count();
  sendJson(server_, 202, response);
}

void WebApp::handleGpio() {
  const DeviceSettings& settings = settings_.get();
  JsonDocument doc;
  const auto& light = gpio_.light();
  const int raw = gpio_.rawLight();
  doc["raw"] = raw;
  doc["dark"] = light.dark;
  doc["bright"] = light.bright;
  doc["enabled"] = light.enabled != 0;
  addModules(doc, gpio_);
  sendRows(server_, doc, "pins", sizeof(kVisiblePins) / sizeof(kVisiblePins[0]), [&](JsonObject item, uint16_t i) {
    const uint8_t gpio = kVisiblePins[i];
    item["gpio"] = gpio;
    item["label"] = gpio_.boardLabel(gpio);
    item["reservation"] = gpio_.reservation(gpio);
    item["configurable"] = gpio_.canConfigure(gpio);
    item["mode"] = settings.gpioMode[gpio] ? "output" : "input";
    if (gpio == kDhtPin) {
      item["state"] = nullptr;
    } else {
      item["state"] = digitalRead(gpio);
    }
    item["bootSensitive"] = gpio == 0 || gpio == 2 || gpio == 15;
  });
}

void WebApp::handleLightSettings() {
  if (!mutationAuthorized()) return sendMessage(403, "Admin password required");
  if (!filesystemReady_) return sendMessage(503, "LittleFS недоступна");
  const auto level = [&](const char* name) -> uint16_t {
    const String n = server_.arg(name);
    if (!n.length() || n.length() > 4) return UINT16_MAX;
    for (size_t i = 0; i < n.length(); ++i) {
      if (n[i] < '0' || n[i] > '9') return UINT16_MAX;
    }
    return static_cast<uint16_t>(n.toInt());
  };
  auto next = gpio_.light();
  next.dark = level("dark");
  next.bright = level("bright");
  const String enabled = server_.arg("enabled");
  if (enabled != "1" && enabled != "0") return sendMessage(400, "Укажите режим датчика света");
  next.enabled = enabled == "1";
  if (server_.hasArg("threshold")) {
    const uint16_t threshold = level("threshold");
    if (threshold < 1 || threshold > 99) return sendMessage(400, "Порог света от 1 до 99 %");
    next.threshold = threshold;
  }
  if (!next.valid()) return sendMessage(400, "Проверьте границы A0");
  if (!gpio_.saveLight(next)) return sendMessage(500, "Ошибка записи настроек датчиков");
  sendMessage(200, "OK");
}

void WebApp::handlePc() {
  const auto& pc = pc_;
  const time_t now = time(nullptr);
  JsonDocument doc;
  doc["ip"] = settings_.get().pcHost;
  doc["checked"] = pc.checked();
  doc["online"] = pc.checked() && pc.online();
  doc["ms"] = pc.latency();
  doc["ageMs"] = pc.checked() ? pc.ageMs() : 0;
  doc["intervalMs"] = PcMonitor::kIntervalMs;
  doc["epoch"] = now >= static_cast<time_t>(kMinimumValidEpoch) ? static_cast<uint32_t>(now) : 0;
  doc["utcOffsetSeconds"] = settings_.get().utcOffsetSeconds;
  doc["since"] = pc.since();
  doc["historyReady"] = pc.historyReady();
  doc["revision"] = pc.revision();
  if (!pc.historyReady() || server_.arg("rev") == String(pc.revision()) || !pc.revision()) {
    sendJson(server_, 200, doc);
    return;
  }
  File file = LittleFS.open(PcMonitor::kPath, "r");
  if (!file) {
    sendMessage(503, "PC history unavailable");
    return;
  }
  String chunk;
  serializeJson(doc, chunk);
  if (doc.overflowed() || !chunk.endsWith("}") || !chunk.reserve(1024)) return noMemory(server_);
  chunk.remove(chunk.length() - 1);
  chunk += F(",\"periods\":[");
  server_.setContentLength(CONTENT_LENGTH_UNKNOWN);
  server_.sendHeader(F("Cache-Control"), F("no-store"));
  server_.send(200, F("application/json; charset=utf-8"), "");
  PcPeriod p;
  bool first = true;
  while (file.read(reinterpret_cast<uint8_t*>(&p), sizeof(p)) == sizeof(p)) {
    if (!PcMonitor::valid(p) || p.end > pc.revision() || p.end <= p.start) continue;
    if (!first) chunk += ',';
    first = false;
    chunk += '[';
    chunk += p.start;
    chunk += ',';
    chunk += p.end;
    chunk += ',';
    chunk += p.online;
    chunk += ']';
    if (chunk.length() >= 960) {
      server_.sendContent(chunk);
      chunk.clear();
      yield();
    }
  }
  chunk += F("]}");
  server_.sendContent(chunk);
  server_.sendContent("");
}

void WebApp::handleWifiScan() {
  const int count = WiFi.scanNetworks(false, true);
  if (count < 0) {
    sendMessage(503, "Wi-Fi scan failed");
    return;
  }
  JsonDocument doc;
  doc["band"] = "2.4GHz";
  doc["fiveGhzSupported"] = false;
  JsonArray networks = doc["networks"].to<JsonArray>();
  for (int i = 0; i < count; ++i) {
    JsonObject item = networks.add<JsonObject>();
    const String ssid = WiFi.SSID(i);
    item["ssid"] = ssid;
    item["hidden"] = ssid.length() == 0;
    item["rssi"] = WiFi.RSSI(i);
    item["channel"] = WiFi.channel(i);
    item["bssid"] = WiFi.BSSIDstr(i);
    item["secure"] = WiFi.encryptionType(i) != ENC_TYPE_NONE;
  }
  WiFi.scanDelete();
  sendJson(server_, 200, doc);
}

void WebApp::handleWifiConnect() {
  if (!mutationAuthorized()) {
    sendMessage(403, "Admin password required");
    return;
  }
  const String ssid = server_.arg("ssid");
  const String password = server_.arg("password");
  if (!ssid.length() || ssid.length() > 32 || password.length() > 64) {
    sendMessage(400, "SSID must be 1-32 characters and password at most 64 characters");
    return;
  }
  if (password.length() > 0 && password.length() < 8) {
    sendMessage(400, "Protected Wi-Fi password must contain at least 8 characters");
    return;
  }
  std::unique_ptr<DeviceSettings> buffer(new (std::nothrow) DeviceSettings(settings_.get()));
  if (!buffer) return noMemory(server_);
  DeviceSettings& candidate = *buffer;
  copyText(candidate.wifiSsid, sizeof(candidate.wifiSsid), ssid.c_str());
  copyText(candidate.wifiPassword, sizeof(candidate.wifiPassword), password.c_str());
  if (!settings_.validate(candidate)) {
    sendMessage(400, "Wi-Fi settings validation failed");
    return;
  }
  if (!settings_.save(candidate)) {
    sendMessage(500, "Wi-Fi settings could not be saved");
    return;
  }
  log_.add(LogLevel::Info, "Wi-Fi changed; reboot scheduled");
  JsonDocument response;
  response["message"] = "Wi-Fi saved; device is rebooting";
  response["rebooting"] = true;
  response["recoveryApOnFailure"] = true;
  sendJson(server_, 200, response);
  rebootPending_ = true;
  rebootAtMs_ = millis() + 1200;
}

void WebApp::handleLogs() {
  JsonDocument doc;
  doc.to<JsonObject>();
  sendRows(server_, doc, "events", log_.size(), [&](JsonObject item, uint16_t i) {
    const EventEntry& value = log_.atChronological(i);
    item["uptimeSeconds"] = value.uptimeSeconds;
    item["level"] = levelName(value.level);
    item["message"] = value.message;
  });
}

void WebApp::handleSettingsGet() {
  const DeviceSettings& value = settings_.get();
  JsonDocument doc;
  doc["sensorIntervalMs"] = value.sensorIntervalMs;
  doc["cryptoIntervalMs"] = value.cryptoIntervalMs;
  doc["pcHost"] = value.pcHost;
  doc["alertTemperatureHigh"] = value.alertTemperatureHigh;
  doc["alertHumidityHigh"] = value.alertHumidityHigh;
  doc["utcOffsetSeconds"] = value.utcOffsetSeconds;
  doc["darkTheme"] = value.darkTheme == 1;
  doc["otaEnabled"] = value.otaEnabled == 1;
  doc["cryptoEnabled"] = value.cryptoEnabled == 1;
  doc["hostname"] = value.hostname;
  doc["wifiSsid"] = value.wifiSsid;
  doc["wifiPasswordSaved"] = value.wifiPassword[0] != '\0';
  JsonArray pairs = doc["pairs"].to<JsonArray>();
  for (uint8_t i = 0; i < value.pairCount; ++i) {
    JsonObject pair = pairs.add<JsonObject>();
    pair["provider"] = value.pairs[i].provider;
    pair["symbol"] = value.pairs[i].symbol;
    pair["quote"] = value.pairs[i].quote;
  }
  JsonArray gpio = doc["gpio"].to<JsonArray>();
  for (uint8_t pin : kVisiblePins) {
    if (!gpio_.canConfigure(pin)) continue;
    JsonObject item = gpio.add<JsonObject>();
    item["gpio"] = pin;
    item["mode"] = value.gpioMode[pin] ? "output" : "input";
    item["state"] = value.gpioState[pin] == 1;
  }
  sendJson(server_, 200, doc);
}

bool WebApp::mutationAuthorized() const {
  const DeviceSettings& value = settings_.get();
  if (!value.otaEnabled) return true;
  return server_.header(F("X-Admin-Password")) == value.otaPassword;
}

void WebApp::handleSettingsPost() {
  if (!mutationAuthorized()) {
    sendMessage(403, "Admin password required");
    return;
  }
  JsonDocument input;
  const DeserializationError error = deserializeJson(input, server_.arg("plain"));
  if (error) {
    sendMessage(400, "Invalid JSON");
    return;
  }
  const std::unique_ptr<DeviceSettings> buffer(new (std::nothrow) DeviceSettings(settings_.get()));
  if (!buffer) {
    sendMessage(503, "Not enough memory to update settings");
    return;
  }
  DeviceSettings& candidate = *buffer;
  if (input["sensorIntervalMs"].is<uint32_t>()) candidate.sensorIntervalMs = input["sensorIntervalMs"];
  if (input["cryptoIntervalMs"].is<uint32_t>()) candidate.cryptoIntervalMs = input["cryptoIntervalMs"];
  if (input["pcHost"].is<const char*>()) {
    const char* host = input["pcHost"];
    if (strlen(host) >= sizeof(candidate.pcHost)) {
      sendMessage(400, "Invalid local IP");
      return;
    }
    copyText(candidate.pcHost, sizeof(candidate.pcHost), host);
  }
  if (input["alertTemperatureHigh"].is<float>()) candidate.alertTemperatureHigh = input["alertTemperatureHigh"];
  if (input["alertHumidityHigh"].is<float>()) candidate.alertHumidityHigh = input["alertHumidityHigh"];
  if (input["utcOffsetSeconds"].is<int32_t>()) candidate.utcOffsetSeconds = input["utcOffsetSeconds"];
  if (input["darkTheme"].is<bool>()) candidate.darkTheme = input["darkTheme"].as<bool>();
  if (input["otaEnabled"].is<bool>()) candidate.otaEnabled = input["otaEnabled"].as<bool>();
  if (input["cryptoEnabled"].is<bool>()) candidate.cryptoEnabled = input["cryptoEnabled"].as<bool>();
  if (input["hostname"].is<const char*>()) copyText(candidate.hostname, sizeof(candidate.hostname), input["hostname"]);
  if (input["wifiSsid"].is<const char*>()) copyText(candidate.wifiSsid, sizeof(candidate.wifiSsid), input["wifiSsid"]);
  if (input["wifiPassword"].is<const char*>() && strlen(input["wifiPassword"]) > 0) {
    copyText(candidate.wifiPassword, sizeof(candidate.wifiPassword), input["wifiPassword"]);
  }
  if (input["otaPassword"].is<const char*>() && strlen(input["otaPassword"]) > 0) {
    copyText(candidate.otaPassword, sizeof(candidate.otaPassword), input["otaPassword"]);
  }
  if (input["pairs"].is<JsonArray>()) {
    JsonArray pairs = input["pairs"];
    if (pairs.size() > kMaxCryptoPairs) {
      sendMessage(400, "Too many crypto pairs");
      return;
    }
    candidate.pairCount = pairs.size();
    memset(candidate.pairs, 0, sizeof(candidate.pairs));
    uint8_t index = 0;
    for (JsonObject pair : pairs) {
      copyText(candidate.pairs[index].provider, sizeof(candidate.pairs[index].provider), pair["provider"] | "");
      copyText(candidate.pairs[index].symbol, sizeof(candidate.pairs[index].symbol), pair["symbol"] | "");
      copyText(candidate.pairs[index].quote, sizeof(candidate.pairs[index].quote), pair["quote"] | "");
      ++index;
    }
  }
  if (input["gpio"].is<JsonArray>()) {
    for (JsonObject item : input["gpio"].as<JsonArray>()) {
      const uint8_t pin = item["gpio"] | 255;
      if (!gpio_.canConfigure(pin)) continue;
      candidate.gpioMode[pin] = String(item["mode"] | "input") == "output" ? 1 : 0;
      candidate.gpioState[pin] = item["state"] | false;
    }
  }
  if (!settings_.validate(candidate)) {
    sendMessage(400, "Settings validation failed");
    return;
  }
  const DeviceSettings& before = settings_.get();
  const bool pcChanged = strcmp(before.pcHost, candidate.pcHost) != 0;
  if (!settings_.save(candidate)) {
    sendMessage(500, "Settings could not be saved");
    return;
  }
  gpio_.apply(settings_.get());
  crypto_.syncConfiguration(settings_.get());
  if (pcChanged) pc_.disconnected();
  log_.add(LogLevel::Info, "Settings saved");
  JsonDocument response;
  response["message"] = "Settings saved";
  response["rebootRecommended"] = true;
  sendJson(server_, 200, response);
}

bool WebApp::otaAuthorized() {
  const DeviceSettings& value = settings_.get();
  return value.otaEnabled && strlen(value.otaPassword) >= 8 &&
         server_.authenticate("admin", value.otaPassword);
}

void WebApp::handleOtaUpload() {
  HTTPUpload& upload = server_.upload();
  if (upload.status == UPLOAD_FILE_START) {
    otaFilesystem_ = false;
    otaAccepted_ = otaAuthorized();
    otaFailed_ = !otaAccepted_;
    if (!otaAccepted_) return;
    pc_.checkpoint();
    otaFilesystem_ = server_.uri().endsWith("/filesystem");
    if (otaFilesystem_ && filesystemReady_) {
      sensors_.setFilesystemReady(false);
      pc_.setFilesystemReady(false);
      diagnostics_.setFilesystemReady(false);
      LittleFS.end();
      filesystemReady_ = false;
    }
    const size_t maxSketchSpace = (ESP.getFreeSketchSpace() - 0x1000) & 0xFFFFF000;
    const bool started = otaFilesystem_ ? Update.begin(FS_PHYS_SIZE, U_FS)
                                        : Update.begin(maxSketchSpace, U_FLASH);
    if (!started) {
      otaFailed_ = true;
      Update.printError(Serial);
      log_.add(LogLevel::Error, "OTA initialization failed");
    } else {
      log_.add(LogLevel::Info, otaFilesystem_ ? "LittleFS OTA upload started" : "Firmware OTA upload started");
    }
  } else if (upload.status == UPLOAD_FILE_WRITE && otaAccepted_ && !otaFailed_) {
    if (Update.write(upload.buf, upload.currentSize) != upload.currentSize) {
      otaFailed_ = true;
      Update.printError(Serial);
      Update.end(false);
    }
    yield();
  } else if (upload.status == UPLOAD_FILE_END && otaAccepted_ && !otaFailed_) {
    if (otaFilesystem_ && upload.totalSize != FS_PHYS_SIZE) {
      otaFailed_ = true;
      Update.end(false);
      log_.add(LogLevel::Error, "LittleFS image size mismatch");
    } else if (!Update.end(!otaFilesystem_)) {
      otaFailed_ = true;
      Update.printError(Serial);
      log_.add(LogLevel::Error, "OTA verification failed");
    }
  } else if (upload.status == UPLOAD_FILE_ABORTED) {
    otaFailed_ = true;
    if (otaAccepted_) Update.end(false);
    if (otaFilesystem_ && !filesystemReady_) {
      filesystemReady_ = LittleFS.begin();
      sensors_.setFilesystemReady(filesystemReady_);
      pc_.setFilesystemReady(filesystemReady_);
      diagnostics_.setFilesystemReady(filesystemReady_);
    }
    log_.add(LogLevel::Warning, "OTA upload aborted");
  }
}

void WebApp::handleOtaComplete() {
  if (!otaAuthorized()) {
    server_.requestAuthentication();
    return;
  }
  if (!otaAccepted_ || otaFailed_ || Update.hasError()) {
    if (otaFilesystem_ && !filesystemReady_) {
      filesystemReady_ = LittleFS.begin();
      sensors_.setFilesystemReady(filesystemReady_);
      pc_.setFilesystemReady(filesystemReady_);
      diagnostics_.setFilesystemReady(filesystemReady_);
    }
    sendMessage(500, "OTA failed; device was not rebooted");
    return;
  }
  log_.add(LogLevel::Info, "OTA completed; reboot scheduled");
  sendMessage(200, "OTA completed; rebooting");
  rebootPending_ = true;
  rebootAtMs_ = millis() + 1200;
}

void WebApp::handleRestart() {
  if (!mutationAuthorized()) {
    sendMessage(403, "Admin password required");
    return;
  }
  sendMessage(200, "Restart scheduled");
  rebootPending_ = true;
  rebootAtMs_ = millis() + 700;
}

void WebApp::loop() {
  if (!rebootPending_) {
    gpio_.poll();
    diagnostics_.sample(wifi_, sensors_, settings_.get().sensorIntervalMs, log_, gpio_);
  }
  server_.handleClient();
  if (rebootPending_ && static_cast<int32_t>(millis() - rebootAtMs_) >= 0) {
    pc_.checkpoint();
    ESP.restart();
  }
}

}  // namespace app
