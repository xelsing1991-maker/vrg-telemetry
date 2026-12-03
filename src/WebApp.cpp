#include "WebApp.h"

#include <ArduinoJson.h>
#include <ESP8266WiFi.h>
#include <LittleFS.h>
#include <Updater.h>
#include <flash_hal.h>
#include <cmath>
#include <time.h>

namespace app {
namespace {

const uint8_t kVisiblePins[] = {16, 5, 4, 0, 2, 14, 12, 13, 15, 3, 1};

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

template <typename T>
void sendJson(ESP8266WebServer& server, int code, const T& doc) {
  String payload;
  serializeJson(doc, payload);
  server.send(code, F("application/json; charset=utf-8"), payload);
}

}  // namespace

WebApp::WebApp(SettingsStore& settings, SensorManager& sensors, CryptoService& crypto,
               EventLog& log, WifiManager& wifi, GpioManager& gpio,
               ServerMonitor& serverMonitor)
    : settings_(settings), sensors_(sensors), crypto_(crypto), log_(log), wifi_(wifi),
      gpio_(gpio), serverMonitor_(serverMonitor) {}

bool WebApp::begin() {
  filesystemReady_ = LittleFS.begin();
  sensors_.setFilesystemReady(filesystemReady_);
  if (filesystemReady_) {
    log_.add(LogLevel::Info, "LittleFS mounted");
  } else {
    log_.add(LogLevel::Error, "LittleFS mount failed");
  }
  server_.collectHeaders("X-Admin-Password");
  configureRoutes();
  server_.begin();
  log_.add(LogLevel::Info, "HTTP dashboard started");
  return filesystemReady_;
}

void WebApp::configureRoutes() {
  server_.on("/", HTTP_GET, [this] { serveFile("/index.html", "text/html; charset=utf-8", "no-cache"); });
  server_.on("/app.css", HTTP_GET, [this] { serveFile("/app.css", "text/css; charset=utf-8", "no-cache"); });
  server_.on("/app.js", HTTP_GET, [this] { serveFile("/app.js", "application/javascript; charset=utf-8", "no-cache"); });
  server_.on("/cat.gif", HTTP_GET, [this] { serveFile("/cat.gif", "image/gif", "public,max-age=86400"); });
  server_.on("/api/system", HTTP_GET, [this] { handleSystem(); });
  server_.on("/api/sensor", HTTP_GET, [this] { handleSensor(); });
  server_.on("/api/history", HTTP_GET, [this] { handleHistory(); });
  server_.on("/api/history.csv", HTTP_GET, [this] { handleCsv(); });
  server_.on("/api/crypto", HTTP_GET, [this] { handleCrypto(); });
  server_.on("/api/crypto/refresh", HTTP_POST, [this] { handleCryptoRefresh(); });
  server_.on("/api/gpio", HTTP_GET, [this] { handleGpio(); });
  server_.on("/api/servers", HTTP_GET, [this] { handleServers(); });
  server_.on("/api/servers/history", HTTP_GET, [this] { handleServerHistory(); });
  server_.on("/api/servers/add", HTTP_POST, [this] { handleServerAdd(); });
  server_.on("/api/servers/remove", HTTP_POST, [this] { handleServerRemove(); });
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
      serveFile("/index.html", "text/html; charset=utf-8", "no-cache");
    } else {
      sendMessage(404, "Route not found");
    }
  });
}

void WebApp::serveFile(const char* path, const char* contentType, const char* cacheControl) {
  if (!filesystemReady_ || !LittleFS.exists(path)) {
    sendMessage(503, "Web asset unavailable; upload LittleFS image");
    return;
  }
  File file = LittleFS.open(path, "r");
  server_.sendHeader(F("Cache-Control"), cacheControl);
  server_.streamFile(file, contentType);
  file.close();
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
  doc["uptimeSeconds"] = millis() / 1000UL;
  doc["resetReason"] = ESP.getResetReason();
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
  doc["utcOffsetSeconds"] = settings_.get().utcOffsetSeconds;
  doc["historyStorageReady"] = sensors_.persistentHistoryReady();
  doc["historyStoredPoints"] = sensors_.persistentHistorySize();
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
  sendJson(server_, 200, doc);
}

void WebApp::handleHistory() {
  uint32_t requestedSeconds = 24UL * 60UL * 60UL;
  if (server_.hasArg("seconds")) {
    const long parsed = server_.arg("seconds").toInt();
    if (parsed >= 60) requestedSeconds = static_cast<uint32_t>(parsed);
  }
  const uint32_t maximumRange = 30UL * 24UL * 60UL * 60UL;
  if (requestedSeconds > maximumRange) requestedSeconds = maximumRange;

  const time_t currentTime = time(nullptr);
  const bool timeSynchronized = currentTime >= static_cast<time_t>(kMinimumValidEpoch);
  const uint32_t nowEpoch = timeSynchronized ? static_cast<uint32_t>(currentTime) : 0;
  const bool usePersistent = requestedSeconds > 3UL * 60UL * 60UL &&
                             timeSynchronized && sensors_.persistentHistoryReady();
  const bool limited = requestedSeconds > 3UL * 60UL * 60UL && !usePersistent;
  uint16_t returned = 0;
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
    if (current.valid && (!lastSentEpoch || nowEpoch - lastSentEpoch >= kLiveHistoryStepSeconds)) {
      appendPoint(nowEpoch, static_cast<int16_t>(lroundf(current.temperature * 10.0F)),
                  static_cast<uint16_t>(lroundf(current.humidity * 10.0F)));
    }
  } else {
    const uint32_t nowUptime = millis() / 1000UL;
    for (uint16_t i = 0; i < sensors_.historySize(); ++i) {
      const HistoryPoint& point = sensors_.historyAtChronological(i);
      const uint32_t ageSeconds = nowUptime - point.uptimeSeconds;
      if (ageSeconds > requestedSeconds) continue;
      const uint32_t timestamp = timeSynchronized && nowEpoch > ageSeconds
                                     ? nowEpoch - ageSeconds
                                     : point.uptimeSeconds;
      appendPoint(timestamp, point.temperature10, point.humidity10);
    }
  }
  flushChunk();

  String metadata;
  metadata.reserve(280);
  metadata += F("],\"returned\":");
  metadata += returned;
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
  server_.setContentLength(CONTENT_LENGTH_UNKNOWN);
  server_.sendHeader(F("Content-Disposition"), F("attachment; filename=vrg-dht11-history.csv"));
  server_.send(200, F("text/csv; charset=utf-8"), "");
  server_.sendContent(F("time_basis,timestamp_seconds,temperature_c,humidity_percent\r\n"));
  bool persistentSent = false;
  const time_t currentTime = time(nullptr);
  if (filesystemReady_ && sensors_.persistentHistoryReady() &&
      currentTime >= static_cast<time_t>(kMinimumValidEpoch)) {
    const uint32_t nowEpoch = static_cast<uint32_t>(currentTime);
    const uint32_t fromEpoch = nowEpoch - 30UL * 24UL * 60UL * 60UL;
    File file = LittleFS.open(kSensorHistoryPath, "r");
    PersistentHistoryPoint point{};
    while (file && file.read(reinterpret_cast<uint8_t*>(&point), sizeof(point)) == sizeof(point)) {
      if (point.epochSeconds < fromEpoch || point.epochSeconds > nowEpoch ||
          point.temperature10 < -400 || point.temperature10 > 800 || point.humidity10 > 1000) {
        continue;
      }
      String line = F("epoch,");
      line += point.epochSeconds;
      line += ',';
      line += String(point.temperature10 / 10.0F, 1);
      line += ',';
      line += String(point.humidity10 / 10.0F, 1);
      line += F("\r\n");
      server_.sendContent(line);
      persistentSent = true;
      yield();
    }
    if (file) file.close();
  }
  if (!persistentSent) {
    for (uint16_t i = 0; i < sensors_.historySize(); ++i) {
      const HistoryPoint& point = sensors_.historyAtChronological(i);
      String line = F("uptime,");
      line += point.uptimeSeconds;
      line += ',';
      line += String(point.temperature10 / 10.0F, 1);
      line += ',';
      line += String(point.humidity10 / 10.0F, 1);
      line += F("\r\n");
      server_.sendContent(line);
      yield();
    }
  }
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
  JsonArray quotes = doc["quotes"].to<JsonArray>();
  for (uint8_t i = 0; i < crypto_.count(); ++i) {
    const CryptoQuote& value = crypto_.at(i);
    JsonObject item = quotes.add<JsonObject>();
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
  }
  sendJson(server_, 200, doc);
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
  JsonArray pins = doc["pins"].to<JsonArray>();
  for (uint8_t gpio : kVisiblePins) {
    JsonObject item = pins.add<JsonObject>();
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
  }
  sendJson(server_, 200, doc);
}

void WebApp::handleServers() {
  const DeviceSettings& settings = settings_.get();
  JsonDocument doc;
  doc["pingStepMs"] = settings.serverPingStepMs;
  JsonArray items = doc["servers"].to<JsonArray>();
  const uint32_t now = millis();
  for (uint8_t i = 0; i < settings.serverCount; ++i) {
    const StoredServer& server = settings.servers[i];
    const ServerPingState& state = serverMonitor_.state(i);
    JsonObject item = items.add<JsonObject>();
    item["id"] = i;
    item["name"] = server.name;
    item["host"] = server.host;
    item["protocol"] = server.protocol;
    item["checked"] = state.checked;
    item["reachable"] = state.reachable;
    item["degraded"] = state.degraded;
    item["replies"] = state.replies;
    item["attempts"] = state.attempts;
    item["ms"] = state.averageMs;
    item["ageMs"] = state.checked ? now - state.checkedAtMs : 0;
  }
  sendJson(server_, 200, doc);
}

void WebApp::handleServerHistory() {
  const DeviceSettings& settings = settings_.get();
  if (!server_.hasArg("id")) {
    sendMessage(400, "Server id required");
    return;
  }
  const int id = server_.arg("id").toInt();
  if (id < 0 || id >= settings.serverCount) {
    sendMessage(404, "Server not found");
    return;
  }

  JsonDocument doc;
  doc["id"] = id;
  doc["name"] = settings.servers[id].name;
  doc["host"] = settings.servers[id].host;
  doc["capacity"] = kServerHistoryCapacity;
  const time_t currentTime = time(nullptr);
  const bool timeSynchronized = currentTime >= static_cast<time_t>(kMinimumValidEpoch);
  const uint32_t nowUptime = millis() / 1000UL;
  doc["timeMode"] = timeSynchronized ? "epoch" : "uptime";
  JsonArray points = doc["points"].to<JsonArray>();
  const uint8_t count = serverMonitor_.historySize(id);
  for (uint8_t i = 0; i < count; ++i) {
    const ServerPingPoint& point = serverMonitor_.historyAtChronological(id, i);
    JsonObject item = points.add<JsonObject>();
    const uint32_t ageSeconds = nowUptime - point.uptimeSeconds;
    item["t"] = timeSynchronized && static_cast<uint32_t>(currentTime) > ageSeconds
                    ? static_cast<uint32_t>(currentTime) - ageSeconds
                    : point.uptimeSeconds;
    item["ms"] = point.milliseconds;
    item["ok"] = point.reachable == 1;
  }
  sendJson(server_, 200, doc);
}

void WebApp::handleServerAdd() {
  if (!mutationAuthorized()) {
    sendMessage(403, "Admin password required");
    return;
  }
  DeviceSettings before = settings_.get();
  DeviceSettings& settings = settings_.mutableSettings();
  const char* error = nullptr;
  if (!serverMonitor_.add(settings, server_.arg("name").c_str(),
                          server_.arg("host").c_str(),
                          server_.arg("protocol").c_str(), error)) {
    settings = before;
    sendMessage(400, error ? error : "Server could not be added");
    return;
  }
  if (!settings_.save()) {
    settings = before;
    sendMessage(500, "Server list could not be saved");
    return;
  }
  serverMonitor_.syncConfiguration(settings);
  log_.add(LogLevel::Info, "VPN server added");
  sendMessage(201, "Server added");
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
  const DeviceSettings before = settings_.get();
  DeviceSettings candidate = before;
  copyText(candidate.wifiSsid, sizeof(candidate.wifiSsid), ssid.c_str());
  copyText(candidate.wifiPassword, sizeof(candidate.wifiPassword), password.c_str());
  if (!settings_.validate(candidate)) {
    sendMessage(400, "Wi-Fi settings validation failed");
    return;
  }
  settings_.mutableSettings() = candidate;
  if (!settings_.save()) {
    settings_.mutableSettings() = before;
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

void WebApp::handleServerRemove() {
  if (!mutationAuthorized()) {
    sendMessage(403, "Admin password required");
    return;
  }
  const String rawId = server_.arg("id");
  const int id = rawId.toInt();
  if (!rawId.length() || String(id) != rawId || id < 0 || id >= kMaxServers) {
    sendMessage(400, "Invalid server index");
    return;
  }
  DeviceSettings before = settings_.get();
  DeviceSettings& settings = settings_.mutableSettings();
  const char* error = nullptr;
  if (!serverMonitor_.remove(settings, static_cast<uint8_t>(id), error)) {
    settings = before;
    sendMessage(400, error ? error : "Server could not be removed");
    return;
  }
  if (!settings_.save()) {
    settings = before;
    sendMessage(500, "Server list could not be saved");
    return;
  }
  serverMonitor_.syncConfiguration(settings);
  log_.add(LogLevel::Info, "VPN server removed");
  sendMessage(200, "Server removed");
}

void WebApp::handleLogs() {
  JsonDocument doc;
  JsonArray values = doc["events"].to<JsonArray>();
  for (uint8_t i = 0; i < log_.size(); ++i) {
    const EventEntry& value = log_.atChronological(i);
    JsonObject item = values.add<JsonObject>();
    item["uptimeSeconds"] = value.uptimeSeconds;
    item["level"] = levelName(value.level);
    item["message"] = value.message;
  }
  sendJson(server_, 200, doc);
}

void WebApp::handleSettingsGet() {
  const DeviceSettings& value = settings_.get();
  JsonDocument doc;
  doc["sensorIntervalMs"] = value.sensorIntervalMs;
  doc["cryptoIntervalMs"] = value.cryptoIntervalMs;
  doc["serverPingStepMs"] = value.serverPingStepMs;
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
  JsonArray servers = doc["servers"].to<JsonArray>();
  for (uint8_t i = 0; i < value.serverCount; ++i) {
    JsonObject server = servers.add<JsonObject>();
    server["name"] = value.servers[i].name;
    server["host"] = value.servers[i].host;
    server["protocol"] = value.servers[i].protocol;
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
  DeviceSettings candidate = settings_.get();
  if (input["sensorIntervalMs"].is<uint32_t>()) candidate.sensorIntervalMs = input["sensorIntervalMs"];
  if (input["cryptoIntervalMs"].is<uint32_t>()) candidate.cryptoIntervalMs = input["cryptoIntervalMs"];
  if (input["serverPingStepMs"].is<uint32_t>()) candidate.serverPingStepMs = input["serverPingStepMs"];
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
  if (input["servers"].is<JsonArray>()) {
    JsonArray servers = input["servers"];
    if (servers.size() > kMaxServers) {
      sendMessage(400, "Too many VPN servers");
      return;
    }
    DeviceSettings restored = candidate;
    restored.serverCount = 0;
    memset(restored.servers, 0, sizeof(restored.servers));
    for (JsonObject item : servers) {
      const char* restoreError = nullptr;
      if (!serverMonitor_.add(restored, item["name"] | "", item["host"] | "",
                              item["protocol"] | "", restoreError)) {
        sendMessage(400, restoreError ? restoreError : "Invalid VPN server backup");
        return;
      }
    }
    candidate = restored;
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
  const DeviceSettings before = settings_.get();
  settings_.mutableSettings() = candidate;
  if (!settings_.save()) {
    settings_.mutableSettings() = before;
    sendMessage(500, "Settings could not be saved");
    return;
  }
  gpio_.apply(settings_.get());
  crypto_.syncConfiguration(settings_.get());
  serverMonitor_.syncConfiguration(settings_.get());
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
    otaAccepted_ = otaAuthorized();
    otaFailed_ = !otaAccepted_;
    if (!otaAccepted_) return;
    otaFilesystem_ = server_.uri().endsWith("/filesystem");
    if (otaFilesystem_ && filesystemReady_) {
      sensors_.setFilesystemReady(false);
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
    }
    yield();
  } else if (upload.status == UPLOAD_FILE_END && otaAccepted_ && !otaFailed_) {
    if (!Update.end(true)) {
      otaFailed_ = true;
      Update.printError(Serial);
      log_.add(LogLevel::Error, "OTA verification failed");
    }
  } else if (upload.status == UPLOAD_FILE_ABORTED) {
    otaFailed_ = true;
    (void)Update.end();
    if (otaFilesystem_ && !filesystemReady_) {
      filesystemReady_ = LittleFS.begin();
      sensors_.setFilesystemReady(filesystemReady_);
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
  server_.handleClient();
  if (rebootPending_ && static_cast<int32_t>(millis() - rebootAtMs_) >= 0) {
    ESP.restart();
  }
}

}  // namespace app
