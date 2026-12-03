#include "CryptoService.h"

#include <ArduinoJson.h>
#include <ESP8266HTTPClient.h>
#include <ESP8266WiFi.h>
#include <WiFiClientSecureBearSSL.h>
#include <cmath>
#include <cctype>
#include <cstdio>
#include <cstring>

namespace app {
namespace {

constexpr uint8_t kSpotAssetCount = 7;
constexpr uint32_t kNetworkStepDelayMs = 1000;
constexpr uint16_t kHttpTimeoutMs = 8000;
constexpr uint16_t kTlsReceiveBufferBytes = 4096;
constexpr uint16_t kTlsTransmitBufferBytes = 512;

struct MarketAsset {
  const char* symbol;
  const char* label;
  const char* category;
  bool futures;
};

const MarketAsset kAssets[kMarketAssetCount] = {
    {"BTCUSDT", "Bitcoin", "crypto", false},
    {"ETHUSDT", "Ethereum", "crypto", false},
    {"BNBUSDT", "BNB", "crypto", false},
    {"SOLUSDT", "Solana", "crypto", false},
    {"XRPUSDT", "XRP", "crypto", false},
    {"DOGEUSDT", "Dogecoin", "crypto", false},
    {"GRAMUSDT", "Gram (ex-TON)", "crypto", false},
    {"QQQUSDT", "Nasdaq-100 proxy", "index", true},
    {"CLUSDT", "WTI oil", "energy", true},
    {"BZUSDT", "Brent oil", "energy", true},
    {"XAUUSDT", "Gold", "metal", true},
    {"XAGUSDT", "Silver", "metal", true},
    {"COPPERUSDT", "Copper", "metal", true},
    {"NATGASUSDT", "Natural gas", "energy", true},
};

const char kSpotBatchUrl[] PROGMEM =
    "https://data-api.binance.vision/api/v3/ticker/price?symbols="
    "%5B%22BTCUSDT%22%2C%22ETHUSDT%22%2C%22BNBUSDT%22%2C%22SOLUSDT%22%2C"
    "%22XRPUSDT%22%2C%22DOGEUSDT%22%2C%22GRAMUSDT%22%5D";

BearSSL::Session futuresSession;

void copyText(char* destination, size_t size, const char* source) {
  strncpy(destination, source ? source : "", size - 1);
  destination[size - 1] = '\0';
}

bool safeToken(const char* value) {
  if (!value || !value[0]) return false;
  for (const char* p = value; *p; ++p) {
    if (!(isalnum(static_cast<unsigned char>(*p)) || *p == '-' || *p == '_')) return false;
  }
  return true;
}

void configureHttp(HTTPClient& http) {
  http.useHTTP10(true);  // ArduinoJson reads the raw stream; avoid chunked transfer encoding.
  http.setReuse(false);
  http.setTimeout(kHttpTimeoutMs);
  http.setUserAgent(F("VRG-ESP8266/1.3"));
  http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
  http.setRedirectLimit(2);
}

void configureTls(BearSSL::WiFiClientSecure& client) {
  client.setBufferSizes(kTlsReceiveBufferBytes, kTlsTransmitBufferBytes);
  client.setInsecure();  // Public prices only; limitation is exposed in the UI.
}

void transportMessage(BearSSL::WiFiClientSecure& client, int httpCode,
                      const char* prefix, char* output, size_t outputSize) {
  char sslText[32]{};
  const int sslCode = client.getLastSSLError(sslText, sizeof(sslText));
  if (sslCode) {
    snprintf(output, outputSize, "%s TLS %d: %.18s", prefix, sslCode, sslText);
  } else if (httpCode > 0) {
    snprintf(output, outputSize, "%s HTTP %d", prefix, httpCode);
  } else {
    const String detail = HTTPClient::errorToString(httpCode);
    snprintf(output, outputSize, "%s %d: %.22s", prefix, httpCode, detail.c_str());
  }
}

}  // namespace

CryptoService::CryptoService(EventLog& log) : log_(log) {
  for (uint8_t i = 0; i < count_; ++i) {
    CryptoQuote& quote = quotes_[i];
    quote.configured = true;
    quote.futures = kAssets[i].futures;
    copyText(quote.provider, sizeof(quote.provider), "Binance");
    copyText(quote.symbol, sizeof(quote.symbol), kAssets[i].symbol);
    copyText(quote.quote, sizeof(quote.quote), "USDT");
    copyText(quote.label, sizeof(quote.label), kAssets[i].label);
    copyText(quote.category, sizeof(quote.category), kAssets[i].category);
    copyText(quote.error, sizeof(quote.error), "Press refresh");
  }
}

void CryptoService::syncConfiguration(const DeviceSettings& settings) {
  (void)settings;
  // Fixed catalog preserves the existing EEPROM layout and saved Wi-Fi settings.
}

void CryptoService::loop(const DeviceSettings& settings) {
  (void)settings;
  if (!refreshing_) return;

  if (WiFi.status() != WL_CONNECTED) {
    for (uint8_t i = 0; i < count_; ++i) {
      if (!quotes_[i].attempted) setError(quotes_[i], "Wi-Fi unavailable");
    }
    finishRefresh();
    return;
  }

  if (lastStepMs_ && millis() - lastStepMs_ < kNetworkStepDelayMs) return;
  lastStepMs_ = millis();

  if (next_ == 0) {
    fetchSpotBatch();
    next_ = kSpotAssetCount;
  } else {
    fetchBinance(quotes_[next_]);
    ++next_;
  }

  if (next_ >= count_) finishRefresh();
}

bool CryptoService::requestRefresh() {
  if (refreshing_ || WiFi.status() != WL_CONNECTED) return false;
  next_ = 0;
  lastStepMs_ = 0;
  succeeded_ = 0;
  failed_ = 0;
  for (uint8_t i = 0; i < count_; ++i) {
    quotes_[i].attempted = false;
    quotes_[i].lastAttemptOk = false;
  }
  refreshing_ = true;
  log_.add(LogLevel::Info, "Market refresh requested");
  return true;
}

bool CryptoService::refreshing() const { return refreshing_; }

uint8_t CryptoService::progress() const {
  if (refreshing_) return next_;
  return lastCompletedMs_ ? count_ : 0;
}

uint8_t CryptoService::succeeded() const { return succeeded_; }

uint8_t CryptoService::failed() const { return failed_; }

uint32_t CryptoService::lastCompletedMs() const { return lastCompletedMs_; }

uint8_t CryptoService::count() const { return count_; }

const CryptoQuote& CryptoService::at(uint8_t index) const { return quotes_[index]; }

bool CryptoService::fetchSpotBatch() {
  BearSSL::WiFiClientSecure client;
  configureTls(client);

  HTTPClient http;
  if (!http.begin(client, FPSTR(kSpotBatchUrl))) {
    for (uint8_t i = 0; i < kSpotAssetCount; ++i) setError(quotes_[i], "Spot HTTPS init failed");
    return false;
  }
  configureHttp(http);

  const int code = http.GET();
  if (code != HTTP_CODE_OK) {
    char message[48];
    transportMessage(client, code, "Spot", message, sizeof(message));
    http.end();
    client.stop();
    for (uint8_t i = 0; i < kSpotAssetCount; ++i) setError(quotes_[i], message);
    return false;
  }

  JsonDocument filter;
  filter[0]["symbol"] = true;
  filter[0]["price"] = true;
  JsonDocument doc;
  const DeserializationError error = deserializeJson(
      doc, http.getStream(), DeserializationOption::Filter(filter));
  http.end();
  client.stop();

  if (error || !doc.is<JsonArray>()) {
    char message[48];
    snprintf(message, sizeof(message), "Spot JSON: %.28s", error ? error.c_str() : "not an array");
    for (uint8_t i = 0; i < kSpotAssetCount; ++i) setError(quotes_[i], message);
    return false;
  }

  bool found[kSpotAssetCount]{};
  for (JsonObject item : doc.as<JsonArray>()) {
    const char* symbol = item["symbol"] | "";
    const char* price = item["price"] | "";
    for (uint8_t i = 0; i < kSpotAssetCount; ++i) {
      if (!strcmp(symbol, quotes_[i].symbol)) {
        found[i] = applyPrice(quotes_[i], price);
        break;
      }
    }
  }

  bool allOk = true;
  for (uint8_t i = 0; i < kSpotAssetCount; ++i) {
    if (!found[i]) {
      if (!quotes_[i].attempted) setError(quotes_[i], "Spot symbol missing");
      allOk = false;
    }
  }
  return allOk;
}

bool CryptoService::fetchBinance(CryptoQuote& quote) {
  if (!safeToken(quote.symbol)) {
    setError(quote, "Invalid market symbol");
    return false;
  }

  BearSSL::WiFiClientSecure client;
  configureTls(client);
  client.setSession(&futuresSession);

  HTTPClient http;
  const String url = String(F("https://fapi.binance.com/fapi/v2/ticker/price?symbol=")) +
                     quote.symbol;
  if (!http.begin(client, url)) {
    setError(quote, "Futures HTTPS init failed");
    return false;
  }
  configureHttp(http);

  const int code = http.GET();
  if (code != HTTP_CODE_OK) {
    char message[48];
    transportMessage(client, code, "Futures", message, sizeof(message));
    http.end();
    client.stop();
    setError(quote, message);
    return false;
  }

  JsonDocument filter;
  filter["price"] = true;
  JsonDocument doc;
  const DeserializationError error = deserializeJson(
      doc, http.getStream(), DeserializationOption::Filter(filter));
  http.end();
  client.stop();
  if (error || !doc["price"].is<const char*>()) {
    char message[48];
    snprintf(message, sizeof(message), "Futures JSON: %.25s", error ? error.c_str() : "price missing");
    setError(quote, message);
    return false;
  }
  return applyPrice(quote, doc["price"].as<const char*>());
}

bool CryptoService::applyPrice(CryptoQuote& quote, const char* price) {
  const float parsed = String(price ? price : "").toFloat();
  quote.attempted = true;
  quote.lastAttemptMs = millis();
  quote.lastAttemptOk = isfinite(parsed) && parsed > 0.0f;
  if (!quote.lastAttemptOk) {
    setError(quote, "Invalid Binance price");
    return false;
  }
  quote.previousPrice = quote.valid && isfinite(quote.price) ? quote.price : NAN;
  quote.price = parsed;
  quote.valid = true;
  quote.updatedAtMs = quote.lastAttemptMs;
  quote.error[0] = '\0';
  return true;
}

void CryptoService::setError(CryptoQuote& quote, const char* message) {
  quote.attempted = true;
  quote.lastAttemptOk = false;
  quote.lastAttemptMs = millis();
  char detail[48];
  snprintf(detail, sizeof(detail), "%.15s: %.29s", quote.symbol, message);
  copyText(quote.error, sizeof(quote.error), detail);
  log_.add(LogLevel::Warning, detail);
}

void CryptoService::finishRefresh() {
  succeeded_ = 0;
  failed_ = 0;
  for (uint8_t i = 0; i < count_; ++i) {
    if (quotes_[i].lastAttemptOk) {
      ++succeeded_;
    } else {
      ++failed_;
    }
  }
  lastCompletedMs_ = millis();
  refreshing_ = false;
  log_.add(failed_ ? LogLevel::Warning : LogLevel::Info,
           failed_ ? "Market refresh completed with errors" : "Market refresh completed");
}

}  // namespace app
