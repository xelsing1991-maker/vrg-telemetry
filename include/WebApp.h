#pragma once

#include <ESP8266WebServer.h>
#include "CryptoService.h"
#include "EventLog.h"
#include "GpioManager.h"
#include "SensorManager.h"
#include "ServerMonitor.h"
#include "SettingsStore.h"
#include "WifiManager.h"

namespace app {

class WebApp {
 public:
  WebApp(SettingsStore& settings, SensorManager& sensors, CryptoService& crypto,
         EventLog& log, WifiManager& wifi, GpioManager& gpio,
         ServerMonitor& serverMonitor);
  bool begin();
  void loop();

 private:
  void configureRoutes();
  void serveFile(const char* path, const char* contentType, const char* cacheControl);
  void sendMessage(int code, const char* message);
  void handleSystem();
  void handleSensor();
  void handleHistory();
  void handleCsv();
  void handleCrypto();
  void handleCryptoRefresh();
  void handleGpio();
  void handleServers();
  void handleServerHistory();
  void handleServerAdd();
  void handleServerRemove();
  void handleWifiScan();
  void handleWifiConnect();
  void handleLogs();
  void handleSettingsGet();
  void handleSettingsPost();
  void handleRestart();
  void handleOtaComplete();
  void handleOtaUpload();
  bool mutationAuthorized() const;
  bool otaAuthorized();

  ESP8266WebServer server_{80};
  SettingsStore& settings_;
  SensorManager& sensors_;
  CryptoService& crypto_;
  EventLog& log_;
  WifiManager& wifi_;
  GpioManager& gpio_;
  ServerMonitor& serverMonitor_;
  bool filesystemReady_ = false;
  bool otaAccepted_ = false;
  bool otaFailed_ = false;
  bool otaFilesystem_ = false;
  bool rebootPending_ = false;
  uint32_t rebootAtMs_ = 0;
};

}  // namespace app
