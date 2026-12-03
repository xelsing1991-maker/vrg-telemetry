#include <Arduino.h>

#include "CryptoService.h"
#include "EventLog.h"
#include "GpioManager.h"
#include "SensorManager.h"
#include "ServerMonitor.h"
#include "SettingsStore.h"
#include "WebApp.h"
#include "WifiManager.h"

namespace {

app::EventLog eventLog;
app::SettingsStore settingsStore;
app::SensorManager sensors(eventLog);
app::CryptoService crypto(eventLog);
app::WifiManager wifi(eventLog);
app::GpioManager gpio(eventLog);
app::ServerMonitor serverMonitor(eventLog);
app::WebApp web(settingsStore, sensors, crypto, eventLog, wifi, gpio, serverMonitor);

bool temperatureAlertActive = false;
bool humidityAlertActive = false;
uint32_t lastAlertCheckMs = 0;

void updateAlerts() {
  if (millis() - lastAlertCheckMs < 1000) return;
  lastAlertCheckMs = millis();
  const app::DeviceSettings& settings = settingsStore.get();
  const app::SensorSnapshot value = sensors.snapshot(settings.sensorIntervalMs);
  if (!value.valid || value.stale) return;

  const bool temperatureHigh = value.temperature >= settings.alertTemperatureHigh;
  const bool humidityHigh = value.humidity >= settings.alertHumidityHigh;
  if (temperatureHigh && !temperatureAlertActive) {
    eventLog.add(app::LogLevel::Warning, "Temperature threshold exceeded");
  } else if (!temperatureHigh && temperatureAlertActive) {
    eventLog.add(app::LogLevel::Info, "Temperature returned below threshold");
  }
  if (humidityHigh && !humidityAlertActive) {
    eventLog.add(app::LogLevel::Warning, "Humidity threshold exceeded");
  } else if (!humidityHigh && humidityAlertActive) {
    eventLog.add(app::LogLevel::Info, "Humidity returned below threshold");
  }
  temperatureAlertActive = temperatureHigh;
  humidityAlertActive = humidityHigh;
}

}  // namespace

void setup() {
  Serial.begin(115200);
  Serial.println();
  Serial.printf("%s %s\n", app::kAppName, app::kVersion);

  if (!settingsStore.begin()) {
    eventLog.add(app::LogLevel::Error, "Settings storage initialization failed");
  } else {
    eventLog.add(app::LogLevel::Info, "Persistent settings loaded");
  }

  gpio.apply(settingsStore.get());
  sensors.begin();
  crypto.syncConfiguration(settingsStore.get());
  serverMonitor.begin(settingsStore.get());
  wifi.begin(settingsStore.get());
  web.begin();

  Serial.print(F("Dashboard IP: "));
  Serial.println(WiFi.status() == WL_CONNECTED ? WiFi.localIP() : WiFi.softAPIP());
}

void loop() {
  const app::DeviceSettings& settings = settingsStore.get();
  wifi.loop(settings);
  sensors.loop(settings.sensorIntervalMs);
  crypto.loop(settings);
  serverMonitor.loop(settings);
  updateAlerts();
  web.loop();
  delay(2);
}
