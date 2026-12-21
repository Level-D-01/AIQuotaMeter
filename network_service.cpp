#include "network_service.h"
#include "config.h"
#include "trust_roots.h"
#include "ota_update.h"

#include <esp_ota_ops.h>
#include <esp_partition.h>

#include <HTTPClient.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <cJSON.h>
#include <algorithm>
#include <cmath>
#include <strings.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <esp_log.h>
#include <esp_timer.h>
#include <time.h>

namespace {
constexpr const char* TAG = "net";
constexpr const char* kDeepSeekUrl = "https://api.deepseek.com/user/balance";
constexpr const char* kXixiapiUrl = "https://xixiapi.io/v1/usage";
constexpr uint32_t kMaxBodyBytes = 16384;
constexpr uint32_t kWifiConnectTimeoutMs = 20000;
constexpr uint32_t kSntpWaitMs = 15000;
constexpr int64_t kMinEpoch = 1767225600LL; // 2026-01-01T00:00:00Z
constexpr uint64_t kSntpPeriodMs = 24ULL * 3600ULL * 1000ULL;
constexpr uint64_t kSntpRetryMs = 5ULL * 60ULL * 1000ULL;
constexpr size_t kMoneyChars = 20;
bool g_parserLogging = true;

void logLine(const char* msg) { Serial.println(msg); }

void localHHMM(int64_t epoch, char* out, size_t cap) {
  const time_t local = static_cast<time_t>(epoch + 8 * 3600LL);
  struct tm t{};
  gmtime_r(&local, &t);
  strftime(out, cap, "%H:%M", &t);
}

// Money is kept as signed 64-bit micro-units (1e-6) rather than float.
// DeepSeek returns decimal strings such as "110.00"; the real xixiapi account
// wallet returned remaining=14.995004 (USD), so two-decimal rounding is not enough.
constexpr int64_t kMoneyScale = 1000000;

bool parseMoneyString(const char* s, int64_t& micros) {
  if(!s) return false;
  while(*s == ' ' || *s == '\t') ++s;
  bool neg = false;
  if(*s == '-') { neg = true; ++s; } else if(*s == '+') ++s;
  int64_t whole = 0; int digits = 0;
  while(*s >= '0' && *s <= '9') { if(++digits > 15) return false; whole = whole * 10 + (*s - '0'); ++s; }
  if(digits == 0) return false;
  int64_t frac = 0; int fdig = 0;
  if(*s == '.') {
    ++s;
    while(*s >= '0' && *s <= '9' && fdig < 6) { frac = frac * 10 + (*s - '0'); ++fdig; ++s; }
    if(fdig == 0) return false;
    while(*s >= '0' && *s <= '9') { if(*s != '0') return false; ++s; } // sub-micro fractions are not silently discarded
  }
  while(*s == ' ' || *s == '\t') ++s;
  if(*s != '\0') return false;
  while(fdig < 6) { frac *= 10; ++fdig; }
  if(whole > (INT64_MAX - frac) / kMoneyScale) return false;
  micros = whole * kMoneyScale + frac;
  if(neg) micros = -micros;
  return true;
}

bool jsonMoneyToMicros(const cJSON* item, int64_t& micros) {
  if(!item) return false;
  if(cJSON_IsString(item)) return parseMoneyString(item->valuestring, micros);
  if(cJSON_IsNumber(item)) {
    if(!std::isfinite(item->valuedouble) || item->valuedouble < -1000000000.0 || item->valuedouble > 1000000000.0) return false;
    char buf[48]; snprintf(buf, sizeof(buf), "%.6f", item->valuedouble);
    return parseMoneyString(buf, micros);
  }
  return false;
}

void formatMicros(int64_t micros, char* out, size_t cap) {
  const bool neg = micros < 0;
  uint64_t v = neg ? static_cast<uint64_t>(-micros) : static_cast<uint64_t>(micros);
  const uint64_t whole = v / kMoneyScale, frac = v % kMoneyScale;
  char f[8]; snprintf(f, sizeof(f), "%06llu", static_cast<unsigned long long>(frac));
  int end = 6; while(end > 2 && f[end - 1] == '0') --end; f[end] = '\0';
  snprintf(out, cap, "%s%llu.%s", neg ? "-" : "", static_cast<unsigned long long>(whole), f);
}

void mapCurrency(const char* unit, char* out, size_t cap) {
  if(!out || cap == 0) return;
  out[0] = '\0';
  if(!unit || !*unit) return;
  if(strcasecmp(unit, "USD") == 0) snprintf(out, cap, "USD");
  else if(strcasecmp(unit, "CNY") == 0 || strcasecmp(unit, "RMB") == 0) snprintf(out, cap, "CNY");
  else snprintf(out, cap, "%s", unit);
}

NetEvent makeBalanceEvent(int provider, ProviderState state, bool usable = true) {
  NetEvent ev; ev.type = NetEventType::Balance; ev.provider = provider; ev.state = state; ev.usable = usable; return ev;
}
void stampSlot(NetEvent& ev, const AppConfig& cfg, int slot) {
  ev.provider = slot; ev.kind = cfg.slotProvider[slot]; ev.profileId = cfg.slotProfileId[slot];
  ev.profileLabel[0] = '\0';
  if(slot >= 0 && slot < 2) { strncpy(ev.profileLabel, cfg.slotLabel[slot], sizeof(ev.profileLabel) - 1); ev.profileLabel[sizeof(ev.profileLabel) - 1] = '\0'; }
}
NetEvent slotEvent(const AppConfig& cfg, int slot, ProviderState state, bool usable = true) {
  NetEvent ev = makeBalanceEvent(slot, state, usable); stampSlot(ev, cfg, slot); return ev;
}

// Returns true if an HTTP response was obtained; statusCode is 0 on transport failure.
bool httpGetJson(const char* url, const char* host, const char* rootPem, const char* apiKey, String& payload, int& statusCode) {
  WiFiClientSecure client;
  client.setCACert(rootPem);
  client.setTimeout(8000);
  client.setHandshakeTimeout(8); // seconds in this Arduino core
  HTTPClient http;
  http.setConnectTimeout(7000);
  http.setTimeout(10000);
  http.setFollowRedirects(HTTPC_DISABLE_FOLLOW_REDIRECTS);
  http.setReuse(false);
  statusCode = 0;
  if(!http.begin(client, String(url))) { if(g_parserLogging) Serial.println("[net] HTTP begin failed"); return false; }
  http.addHeader("Accept", "application/json");
  http.addHeader("Authorization", String("Bearer ") + apiKey);
  http.setUserAgent(String("AIQuotaMeter/") + cfg::kFirmwareVersion);
  statusCode = http.GET();
  if(statusCode <= 0) {
    if(g_parserLogging) {
      char tlsErr[128] = {}; const int tlsCode = client.lastError(tlsErr, sizeof(tlsErr));
      Serial.printf("[net] GET %s transport error %d (%s), tls=%d %s, heap=%lu\n", host, statusCode, http.errorToString(statusCode).c_str(), tlsCode, tlsErr, static_cast<unsigned long>(ESP.getFreeHeap()));
      IPAddress ip; if(WiFi.hostByName(host, ip)) Serial.printf("[net] DNS %s=%s\n", host, ip.toString().c_str());
    }
    http.end();
    return false;
  }
  if(statusCode == 200) {
    const int size = http.getSize();
    if(size > static_cast<int>(kMaxBodyBytes)) { if(g_parserLogging) Serial.println("[net] response exceeds cap"); http.end(); statusCode = -100; return false; }
    payload = http.getString();
  }
  http.end();
  if(statusCode != 200) { if(g_parserLogging) Serial.printf("[net] GET HTTP %d\n", statusCode); return true; }
  if(payload.length() == 0 || payload.length() > kMaxBodyBytes) { if(g_parserLogging) Serial.println("[net] response empty/over cap"); statusCode = -100; return false; }
  return true;
}

NetEvent deepSeekFromPayload(const String& payload) {
  cJSON* root = cJSON_ParseWithLength(payload.c_str(), payload.length());
  if(!root || !cJSON_IsObject(root)) { if(root) cJSON_Delete(root); if(g_parserLogging) Serial.println("[net] DeepSeek JSON parse failed"); return makeBalanceEvent(0, ProviderState::ProtocolError); }
  const cJSON* avail = cJSON_GetObjectItemCaseSensitive(root, "is_available");
  const cJSON* infos = cJSON_GetObjectItemCaseSensitive(root, "balance_infos");
  if(!cJSON_IsBool(avail) || !cJSON_IsArray(infos) || cJSON_GetArraySize(infos) <= 0) { cJSON_Delete(root); if(g_parserLogging) Serial.println("[net] DeepSeek response missing fields"); return makeBalanceEvent(0, ProviderState::ProtocolError); }
  const cJSON* chosen = nullptr; int validCount = 0;
  cJSON* it = nullptr; cJSON_ArrayForEach(it, infos) { int64_t c = 0; const cJSON* cur = cJSON_GetObjectItemCaseSensitive(it, "currency"); const cJSON* total = cJSON_GetObjectItemCaseSensitive(it, "total_balance"); if(cJSON_IsString(cur) && jsonMoneyToMicros(total, c) && c >= 0) { ++validCount; if(strcasecmp(cur->valuestring, "CNY") == 0) chosen = it; else if(!chosen) chosen = it; } }
  if(!chosen) { cJSON_Delete(root); if(g_parserLogging) Serial.println("[net] DeepSeek no usable balance"); return makeBalanceEvent(0, ProviderState::ProtocolError); }
  int64_t micros = 0; const cJSON* cur = cJSON_GetObjectItemCaseSensitive(chosen, "currency"); jsonMoneyToMicros(cJSON_GetObjectItemCaseSensitive(chosen, "total_balance"), micros);
  NetEvent ev = makeBalanceEvent(0, ProviderState::Fresh, cJSON_IsTrue(avail));
  formatMicros(micros, ev.amount, sizeof(ev.amount));
  mapCurrency(cur->valuestring, ev.currency, sizeof(ev.currency));
  localHHMM(time(nullptr), ev.updated, sizeof(ev.updated));
  if(validCount > 1) { const size_t n = strlen(ev.updated); snprintf(ev.updated + n, sizeof(ev.updated) - n, " +%dccy", validCount - 1); }
  cJSON_Delete(root);
  return ev;
}

NetEvent xixiapiFromPayload(const String& payload) {
  cJSON* root = cJSON_ParseWithLength(payload.c_str(), payload.length());
  if(!root || !cJSON_IsObject(root)) { if(root) cJSON_Delete(root); if(g_parserLogging) Serial.println("[net] xixiapi JSON parse failed"); return makeBalanceEvent(1, ProviderState::ProtocolError); }
  const cJSON* quota = cJSON_GetObjectItemCaseSensitive(root, "quota");
  const cJSON* active = cJSON_GetObjectItemCaseSensitive(root, "is_active");
  const cJSON* valid = cJSON_GetObjectItemCaseSensitive(root, "isValid");
  bool usable = true;
  if(cJSON_IsBool(active)) usable = cJSON_IsTrue(active);
  else if(cJSON_IsBool(valid)) usable = cJSON_IsTrue(valid);
  const cJSON* rem = cJSON_GetObjectItemCaseSensitive(root, "remaining");
  if(!rem && cJSON_IsObject(quota)) rem = cJSON_GetObjectItemCaseSensitive(quota, "remaining");
  if(!rem) rem = cJSON_GetObjectItemCaseSensitive(root, "balance");
  if(!rem) { cJSON_Delete(root); if(g_parserLogging) Serial.println("[net] xixiapi no remaining field"); return makeBalanceEvent(1, ProviderState::ProtocolError); }
  int64_t micros = 0;
  if(cJSON_IsNumber(rem) && rem->valuedouble == -1.0) {
    NetEvent ev = makeBalanceEvent(1, ProviderState::Fresh, usable);
    snprintf(ev.amount, sizeof(ev.amount), "UNLIMITED");
    ev.currency[0] = '\0'; localHHMM(time(nullptr), ev.updated, sizeof(ev.updated)); cJSON_Delete(root); return ev;
  }
  if(!jsonMoneyToMicros(rem, micros) || micros < 0) { cJSON_Delete(root); if(g_parserLogging) Serial.println("[net] xixiapi invalid remaining"); return makeBalanceEvent(1, ProviderState::ProtocolError); }
  NetEvent ev = makeBalanceEvent(1, ProviderState::Fresh, usable);
  formatMicros(micros, ev.amount, sizeof(ev.amount));
  const cJSON* unit = cJSON_GetObjectItemCaseSensitive(root, "unit");
  if(!cJSON_IsString(unit) && cJSON_IsObject(quota)) unit = cJSON_GetObjectItemCaseSensitive(quota, "unit");
  if(cJSON_IsString(unit)) mapCurrency(unit->valuestring, ev.currency, sizeof(ev.currency));
  localHHMM(time(nullptr), ev.updated, sizeof(ev.updated));
  cJSON_Delete(root);
  return ev;
}
} // namespace

bool NetworkService::begin(const AppConfig& cfg) {
  events_ = xQueueCreate(16, sizeof(NetEvent));
  cfgLock_ = xSemaphoreCreateMutex();
  scanLock_ = xSemaphoreCreateMutex();
  if(!events_ || !cfgLock_ || !scanLock_) return false;
  config_ = cfg; configVersion_.store(1);
  BaseType_t ok = xTaskCreatePinnedToCore(taskEntry, "netTask", 16384, this, 1, &task_, 0);
  if(ok != pdPASS) return false;
  return true;
}

void NetworkService::reconfigure(const AppConfig& cfg) {
  if(!cfgLock_) return;
  xSemaphoreTake(cfgLock_, portMAX_DELAY); config_ = cfg; configVersion_.fetch_add(1); xSemaphoreGive(cfgLock_);
  wifiLastResult_.store(0); wifiLink_.store(0);
  if(scanLock_) { xSemaphoreTake(scanLock_, portMAX_DELAY); wifiIp_[0] = '\0'; wifiRssi_ = 0; xSemaphoreGive(scanLock_); }
}

void NetworkService::markWifiCredentialsChanged() { wifiLastResult_.store(0); wifiLink_.store(0); }

bool NetworkService::requestWifiScan() {
  if(!task_) return false;
  bool expected = false;
  if(!scanInProgress_.compare_exchange_strong(expected, true)) return false;
  scanRequested_.store(true);
  return true;
}

void NetworkService::getWifiStatus(WifiRuntimeStatus& status, WifiScanEntry* scans, int maxScans, int& scanCount) {
  status = WifiRuntimeStatus{}; scanCount = 0;
  if(cfgLock_) { xSemaphoreTake(cfgLock_, portMAX_DELAY); status.configured = config_.wifiReady(); strncpy(status.ssid, config_.wifiSsid, sizeof(status.ssid) - 1); xSemaphoreGive(cfgLock_); }
  status.link = wifiLink_.load(); status.lastResult = wifiLastResult_.load();
  status.scanning = scanInProgress_.load(); status.scanOk = scanOk_.load(); status.scanVersion = scanVersion_.load();
  if(scanLock_) {
    xSemaphoreTake(scanLock_, portMAX_DELAY);
    status.rssi = wifiRssi_; strncpy(status.ip, wifiIp_, sizeof(status.ip) - 1);
    scanCount = scanCount_;
    if(scans) for(int i = 0; i < scanCount && i < maxScans; ++i) scans[i] = scans_[i];
    xSemaphoreGive(scanLock_);
  }
}

void NetworkService::requestRefresh(uint8_t providerMask) { manualMask_.fetch_or(providerMask); }

bool NetworkService::requestOta(const char* manifestUrl) {
  if(!cfgLock_ || !otaIsHttpsUrl(manifestUrl, cfg::kOtaUrlMax)) return false;
  xSemaphoreTake(cfgLock_, portMAX_DELAY);
  if(otaActive_.load()) { xSemaphoreGive(cfgLock_); return false; }
  strncpy(otaUrl_, manifestUrl, sizeof(otaUrl_) - 1); otaUrl_[sizeof(otaUrl_) - 1] = '\0';
  otaActive_.store(true); otaRequested_.store(true);
  xSemaphoreGive(cfgLock_);
  return true;
}

const char* otaStageName(OtaStage stage) {
  switch(stage) {
    case OtaStage::Preparing: return "preparing";
    case OtaStage::Downloading: return "downloading";
    case OtaStage::Verifying: return "verifying";
    case OtaStage::Rebooting: return "rebooting";
    case OtaStage::Failed: return "failed";
    default: return "idle";
  }
}

void NetworkService::printOtaStatus() {
  const esp_partition_t* running = esp_ota_get_running_partition();
  const esp_partition_t* next = esp_ota_get_next_update_partition(nullptr);
  esp_ota_img_states_t state = ESP_OTA_IMG_UNDEFINED;
  if(running) esp_ota_get_state_partition(running, &state);
  const OtaStage stage = static_cast<OtaStage>(otaStage_.load());
  Serial.printf("[ota] fw=%s running=%s offset=0x%lx state=%d next=%s next_size=%lu busy=%d stage=%s percent=%u\n",
                cfg::kFirmwareVersion, running ? running->label : "none", running ? static_cast<unsigned long>(running->address) : 0UL, static_cast<int>(state),
                next ? next->label : "none", next ? static_cast<unsigned long>(next->size) : 0UL, otaActive_.load() ? 1 : 0, otaStageName(stage), static_cast<unsigned>(otaPercent_.load()));
}

void NetworkService::otaProgressThunk(void* ctx, OtaStage stage, uint8_t percent) { static_cast<NetworkService*>(ctx)->publishOta(stage, percent); }

void NetworkService::publishOta(OtaStage stage, uint8_t percent) {
  otaStage_.store(static_cast<uint8_t>(stage)); otaPercent_.store(percent);
  NetEvent ev; ev.type = NetEventType::OtaStatus; ev.otaStage = static_cast<uint8_t>(stage); ev.otaPercent = percent; send(ev);
  const uint8_t s = static_cast<uint8_t>(stage);
  if(s != otaLoggedStage_ || stage != OtaStage::Downloading || percent == 100 || percent >= otaLoggedPercent_ + 10) {
    Serial.printf("[ota] %s percent=%u\n", otaStageName(stage), static_cast<unsigned>(percent));
    otaLoggedStage_ = s; otaLoggedPercent_ = percent;
  }
}

void NetworkService::runOtaRequest(const AppConfig& cfg, const char* manifestUrl) {
  otaLoggedStage_ = 255; otaLoggedPercent_ = 0;
  publishOta(OtaStage::Preparing, 0);
  auto fail = [&](const char* why) {
    Serial.printf("[ota] FAILED: %s (old firmware remains active)\n", why);
    WiFi.disconnect(true); WiFi.mode(WIFI_OFF); wifiLink_.store(0); wifiLastResult_.store(3);
    NetEvent ws; ws.type = NetEventType::WifiState; ws.wifiConfigured = cfg.wifiReady(); ws.wifiConnected = false; send(ws);
    publishOta(OtaStage::Failed, 0);
  };
  if(!cfg.wifiReady()) { fail("Wi-Fi not configured"); return; }
  NetEvent ws; ws.type = NetEventType::WifiState; ws.wifiConfigured = true; ws.wifiConnected = false; send(ws);
  wifiLink_.store(1); wifiLastResult_.store(1);
  const bool wifiOk = connectWifi(cfg);
  if(!wifiOk) { wifiLink_.store(0); wifiLastResult_.store(3); fail("Wi-Fi connect failed"); return; }
  wifiLink_.store(2); wifiLastResult_.store(2);
  if(scanLock_) { xSemaphoreTake(scanLock_, portMAX_DELAY); wifiRssi_ = static_cast<int16_t>(WiFi.RSSI()); snprintf(wifiIp_, sizeof(wifiIp_), "%s", WiFi.localIP().toString().c_str()); xSemaphoreGive(scanLock_); }
  ws.wifiConnected = true; send(ws);
  Serial.printf("[net] Wi-Fi connected: %s rssi=%d (OTA window)\n", WiFi.localIP().toString().c_str(), WiFi.RSSI());
  bool haveValidTime = time(nullptr) >= kMinEpoch;
  if(!haveValidTime) {
    haveValidTime = syncSntp();
    if(haveValidTime) {
      NetEvent te; te.type = NetEventType::TimeSync; te.epoch = static_cast<int64_t>(time(nullptr)); send(te);
      Serial.printf("[net] SNTP synced epoch=%lld\n", static_cast<long long>(te.epoch));
    }
  }
  if(!haveValidTime) { fail("system time invalid for TLS"); return; }
  char reason[96] = {};
  const bool ok = otaUpdateFromManifest(manifestUrl, otaProgressThunk, this, reason, sizeof(reason));
  if(!ok) { fail(reason[0] ? reason : "unknown error"); return; }
  publishOta(OtaStage::Rebooting, 100);
  Serial.println("[ota] verified and boot slot set; restarting\n");
  delay(500);
  esp_restart();
}

bool NetworkService::loadConfig(AppConfig& cfg, uint32_t& version) {
  if(!cfgLock_) return false;
  xSemaphoreTake(cfgLock_, portMAX_DELAY); cfg = config_; version = configVersion_.load(); xSemaphoreGive(cfgLock_);
  return true;
}

bool NetworkService::popEvent(NetEvent& out) {
  return events_ && xQueueReceive(events_, &out, 0) == pdTRUE;
}

void NetworkService::send(const NetEvent& ev) {
  NetEvent stamped = ev; stamped.configVersion = taskVersion_;
  if(events_ && xQueueSend(events_, &stamped, 0) != pdTRUE) ESP_LOGW(TAG, "event queue full");
}

void IRAM_ATTR NetworkService::taskEntry(void* arg) {
  static_cast<NetworkService*>(arg)->taskLoop();
}

bool NetworkService::connectWifi(const AppConfig& cfg) {
  WiFi.persistent(false);
  WiFi.setAutoReconnect(false);
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);
  WiFi.setHostname("ai-quota-meter");
  WiFi.begin(cfg.wifiSsid, cfg.wifiPass[0] ? cfg.wifiPass : nullptr);
  const uint32_t start = millis();
  while(millis() - start < kWifiConnectTimeoutMs) {
    const wl_status_t st = WiFi.status();
    if(st == WL_CONNECTED) { vTaskDelay(pdMS_TO_TICKS(150)); return true; }
    if(st == WL_CONNECT_FAILED || st == WL_NO_SSID_AVAIL || st == WL_CONNECTION_LOST) { /* wait until timeout; some APs need a retry */ }
    vTaskDelay(pdMS_TO_TICKS(150));
  }
  Serial.printf("[net] Wi-Fi connect timeout status=%d\n", static_cast<int>(WiFi.status()));
  return false;
}

bool NetworkService::syncSntp() {
  // NTP is attempted before any certificate-validated request when system time is not yet valid.
  configTime(0, 0, "ntp.aliyun.com", "ntp.tencent.com", "pool.ntp.org");
  const uint32_t start = millis();
  while(millis() - start < kSntpWaitMs) {
    const time_t now = time(nullptr);
    if(now >= kMinEpoch) return true;
    vTaskDelay(pdMS_TO_TICKS(250));
  }
  Serial.println("[net] SNTP timeout");
  return false;
}

NetEvent NetworkService::fetchDeepSeek(const AppConfig& cfg, const char* apiKey) {
  (void)cfg;
  String payload; int code = 0;
  const bool have = httpGetJson(kDeepSeekUrl, "api.deepseek.com", roots::kDeepSeek, apiKey, payload, code);
  if(code == 401 || code == 403) return makeBalanceEvent(0, ProviderState::AuthError);
  if(!have) return makeBalanceEvent(0, ProviderState::NetworkError);
  if(code != 200) return makeBalanceEvent(0, ProviderState::NetworkError);
  return deepSeekFromPayload(payload);
}

NetEvent NetworkService::fetchXixiapi(const AppConfig& cfg, const char* apiKey) {
  (void)cfg;
  String payload; int code = 0;
  const bool have = httpGetJson(kXixiapiUrl, "xixiapi.io", roots::kXixiapi, apiKey, payload, code);
  if(code == 401 || code == 403) return makeBalanceEvent(1, ProviderState::AuthError);
  if(!have) return makeBalanceEvent(1, ProviderState::NetworkError);
  if(code != 200) return makeBalanceEvent(1, ProviderState::NetworkError);
  return xixiapiFromPayload(payload);
}

NetEvent NetworkService::fetchProvider(const AppConfig& cfg, int index) {
  if(index < 0 || index > 1 || !cfg.slotReady(index)) return slotEvent(cfg, index < 0 || index > 1 ? 0 : index, ProviderState::NotConfigured);
  NetEvent ev = (cfg.slotProvider[index] == kProviderDeepSeek ? fetchDeepSeek(cfg, cfg.slotKey[index]) : fetchXixiapi(cfg, cfg.slotKey[index]));
  ev.provider = index; ev.kind = cfg.slotProvider[index]; ev.profileId = cfg.slotProfileId[index];
  ev.profileLabel[0] = '\0'; strncpy(ev.profileLabel, cfg.slotLabel[index], sizeof(ev.profileLabel) - 1); ev.profileLabel[sizeof(ev.profileLabel) - 1] = '\0';
  return ev;
}

bool NetworkService::runParserSelfTests() {
  g_parserLogging = false;
  int passed = 0, failed = 0;
  auto check = [&](bool ok, const char* name) { if(ok) ++passed; else { ++failed; Serial.printf("[selftest] FAIL %s\n", name); } };
  auto fresh = [](const NetEvent& e) { return e.type == NetEventType::Balance && e.state == ProviderState::Fresh; };

  NetEvent ds = deepSeekFromPayload(String("{\"is_available\":true,\"balance_infos\":[{\"currency\":\"CNY\",\"total_balance\":\"110.00\",\"granted_balance\":\"10.00\",\"topped_up_balance\":\"100.00\"}]}"));
  check(fresh(ds) && ds.provider == 0 && strcmp(ds.currency, "CNY") == 0 && strcmp(ds.amount, "110.00") == 0 && ds.usable, "DeepSeek CNY total_balance");
  NetEvent ds2 = deepSeekFromPayload(String("{\"is_available\":false,\"balance_infos\":[{\"currency\":\"USD\",\"total_balance\":\"5.00\"},{\"currency\":\"CNY\",\"total_balance\":\"12.34\"}]}"));
  check(fresh(ds2) && strcmp(ds2.currency, "CNY") == 0 && strcmp(ds2.amount, "12.34") == 0 && !ds2.usable && strstr(ds2.updated, "+1ccy") != nullptr, "DeepSeek multi-currency preference");
  NetEvent badDs = deepSeekFromPayload(String("{\"is_available\":true}"));
  check(badDs.state == ProviderState::ProtocolError, "DeepSeek incomplete payload rejected");

  NetEvent xx = xixiapiFromPayload(String("{\"mode\":\"unrestricted\",\"isValid\":true,\"planName\":\"wallet\",\"remaining\":42.5,\"unit\":\"USD\",\"balance\":42.5}"));
  check(fresh(xx) && xx.provider == 1 && strcmp(xx.currency, "USD") == 0 && strcmp(xx.amount, "42.50") == 0 && xx.usable, "xixiapi remaining USD");
  NetEvent xxq = xixiapiFromPayload(String("{\"mode\":\"quota_limited\",\"isValid\":true,\"quota\":{\"limit\":100,\"used\":20,\"remaining\":80,\"unit\":\"CNY\"},\"remaining\":80,\"unit\":\"CNY\"}"));
  check(fresh(xxq) && strcmp(xxq.currency, "CNY") == 0 && strcmp(xxq.amount, "80.00") == 0, "xixiapi quota.remaining CNY");
  NetEvent xxf = xixiapiFromPayload(String("{\"isValid\":false,\"remaining\":\"7.08\",\"unit\":\"USD\"}"));
  check(fresh(xxf) && strcmp(xxf.amount, "7.08") == 0 && !xxf.usable, "xixiapi invalid account flag");
  NetEvent xxReal = xixiapiFromPayload(String("{\"balance\":14.995004,\"isValid\":true,\"mode\":\"unrestricted\",\"planName\":\"钱包余额\",\"remaining\":14.995004,\"unit\":\"USD\"}"));
  check(fresh(xxReal) && strcmp(xxReal.currency, "USD") == 0 && strcmp(xxReal.amount, "14.995004") == 0 && xxReal.usable, "xixiapi observed six-decimal remaining");
  NetEvent xxnone = xixiapiFromPayload(String("{\"isValid\":true,\"quota\":{\"limit\":100}}"));
  check(xxnone.state == ProviderState::ProtocolError, "xixiapi missing balance rejected");
  NetEvent badXx = xixiapiFromPayload(String("{\"remaining\":"));
  check(badXx.state == ProviderState::ProtocolError, "xixiapi malformed JSON rejected");

  g_parserLogging = true;
  Serial.printf("[selftest] balance parsers: %d passed, %d failed\n", passed, failed);
  return failed == 0;
}

void NetworkService::taskLoop() {
  uint32_t seenVersion = 0;
  uint64_t nextDue[2] = {0, 0};
  uint32_t failures[2] = {0, 0};
  bool blocked[2] = {false, false};
  uint64_t nextSntp = 0;
  uint64_t nextWifiRetry = 0;
  bool emittedNoWifi = false;

  for(;;) {
    AppConfig cfg; uint32_t version = 0; loadConfig(cfg, version);
    taskVersion_ = version;
    if(version != seenVersion) {
      if(seenVersion != 0) { WiFi.disconnect(true); WiFi.mode(WIFI_OFF); }
      seenVersion = version;
      nextDue[0] = nextDue[1] = 0; failures[0] = failures[1] = 0; blocked[0] = blocked[1] = false; nextSntp = 0; nextWifiRetry = 0; emittedNoWifi = false;
      NetEvent ws; ws.type = NetEventType::WifiState; ws.wifiConfigured = cfg.wifiReady(); ws.wifiConnected = false; send(ws);
      for(int i = 0; i < 2; ++i) send(slotEvent(cfg, i, cfg.slotReady(i) ? ProviderState::Idle : ProviderState::NotConfigured));
      Serial.printf("[net] config loaded: wifi=%d slot0=%s slot1=%s poll=%us\n", static_cast<int>(cfg.wifiReady()), cfg.slotReady(0) ? cfg.slotLabel[0] : "(none)", cfg.slotReady(1) ? cfg.slotLabel[1] : "(none)", static_cast<unsigned>(cfg.pollSeconds));
    }

    const uint8_t manual = manualMask_.exchange(0);
    const uint64_t now0 = uptimeMs();
    if(manual) {
      for(int i = 0; i < 2; ++i) if(manual & (1u << i)) { if(cfg.slotReady(i)) { blocked[i] = false; failures[i] = 0; nextDue[i] = now0; } }
      nextWifiRetry = now0;
    }

    if(scanRequested_.exchange(false)) {
      busy_.store(true);
      WiFi.persistent(false); WiFi.setAutoReconnect(false);
      WiFi.mode(WIFI_STA); WiFi.setSleep(false); WiFi.disconnect(); WiFi.scanDelete();
      const int found = WiFi.scanNetworks(false, true, false, 220);
      WifiScanEntry tmp[16]; int count = 0;
      for(int i = 0; i < found && count < 16; ++i) {
        String nm = WiFi.SSID(i); if(nm.length() == 0) continue;
        const int rssi = WiFi.RSSI(i); const bool secure = WiFi.encryptionType(i) != WIFI_AUTH_OPEN;
        int foundAt = -1; for(int j = 0; j < count; ++j) if(strcmp(tmp[j].ssid, nm.c_str()) == 0) { foundAt = j; break; }
        if(foundAt >= 0) { if(rssi > tmp[foundAt].rssi) { tmp[foundAt].rssi = static_cast<int16_t>(rssi); tmp[foundAt].channel = static_cast<uint8_t>(WiFi.channel(i)); tmp[foundAt].secure = secure; } continue; }
        WifiScanEntry& e = tmp[count++]; memset(&e, 0, sizeof(e)); strncpy(e.ssid, nm.c_str(), sizeof(e.ssid) - 1); e.rssi = static_cast<int16_t>(rssi); e.channel = static_cast<uint8_t>(WiFi.channel(i)); e.secure = secure;
      }
      for(int i = 0; i < count; ++i) for(int j = i + 1; j < count; ++j) if(tmp[j].rssi > tmp[i].rssi) { WifiScanEntry s = tmp[i]; tmp[i] = tmp[j]; tmp[j] = s; }
      if(scanLock_) { xSemaphoreTake(scanLock_, portMAX_DELAY); memset(scans_, 0, sizeof(scans_)); for(int i = 0; i < count; ++i) scans_[i] = tmp[i]; scanCount_ = static_cast<uint8_t>(count); xSemaphoreGive(scanLock_); }
      scanOk_.store(found >= 0); WiFi.scanDelete(); WiFi.disconnect(true); WiFi.mode(WIFI_OFF); wifiLink_.store(0);
      scanVersion_.fetch_add(1); scanInProgress_.store(false); busy_.store(false);
      Serial.printf("[wifi] scan complete: %d networks (stored %d)\n", found, count);
      vTaskDelay(pdMS_TO_TICKS(80)); continue;
    }
    if(otaRequested_.exchange(false)) {
      busy_.store(true);
      char manifestUrl[cfg::kOtaUrlMax]{};
      xSemaphoreTake(cfgLock_, portMAX_DELAY);
      strncpy(manifestUrl, otaUrl_, sizeof(manifestUrl) - 1);
      xSemaphoreGive(cfgLock_);
      runOtaRequest(cfg, manifestUrl);
      otaActive_.store(false);
      busy_.store(false);
      vTaskDelay(pdMS_TO_TICKS(100));
      continue;
    }

    if(!cfg.wifiReady()) {
      if(!emittedNoWifi) { emittedNoWifi = true; Serial.println("[net] Wi-Fi not configured; waiting for USB provisioning"); }
      busy_.store(false); vTaskDelay(pdMS_TO_TICKS(250)); continue;
    }

    const uint64_t now = uptimeMs();
    const bool sntpDue = nextSntp == 0 || now >= nextSntp;
    const bool due0 = cfg.slotReady(0) && !blocked[0] && now >= nextDue[0];
    const bool due1 = cfg.slotReady(1) && !blocked[1] && now >= nextDue[1];
    if((!sntpDue && !due0 && !due1) || now < nextWifiRetry) { busy_.store(false); vTaskDelay(pdMS_TO_TICKS(200)); continue; }

    busy_.store(true);
    NetEvent ws; ws.type = NetEventType::WifiState; ws.wifiConfigured = true; ws.wifiConnected = false; send(ws);
    wifiLink_.store(1); wifiLastResult_.store(1);
    const bool wifiOk = connectWifi(cfg);
    if(!wifiOk) {
      wifiLink_.store(0); wifiLastResult_.store(3);
      ws.wifiConnected = false; send(ws);
      if(sntpDue) nextSntp = now + 30000;
      for(int i = 0; i < 2; ++i) if((i == 0 && due0) || (i == 1 && due1)) {
        NetEvent fe = slotEvent(cfg, i, ProviderState::NetworkError); send(fe);
        failures[i] = std::min<uint32_t>(failures[i] + 1, 6);
        const uint32_t back = std::min<uint32_t>(1800, 60u << std::min<uint32_t>(failures[i] - 1, 5));
        nextDue[i] = uptimeMs() + static_cast<uint64_t>(back) * 1000ULL;
      }
      WiFi.disconnect(true); WiFi.mode(WIFI_OFF); nextWifiRetry = uptimeMs() + 60000ULL; busy_.store(false); vTaskDelay(pdMS_TO_TICKS(200)); continue;
    }
    wifiLink_.store(2); wifiLastResult_.store(2);
    if(scanLock_) { xSemaphoreTake(scanLock_, portMAX_DELAY); wifiRssi_ = static_cast<int16_t>(WiFi.RSSI()); snprintf(wifiIp_, sizeof(wifiIp_), "%s", WiFi.localIP().toString().c_str()); xSemaphoreGive(scanLock_); }
    ws.wifiConnected = true; send(ws);
    Serial.printf("[net] Wi-Fi connected: %s rssi=%d\n", WiFi.localIP().toString().c_str(), WiFi.RSSI());

    bool haveValidTime = time(nullptr) >= kMinEpoch;
    if(sntpDue) {
      const bool synced = syncSntp();
      if(synced) {
        haveValidTime = true;
        nextSntp = uptimeMs() + kSntpPeriodMs;
        NetEvent te; te.type = NetEventType::TimeSync; te.epoch = static_cast<int64_t>(time(nullptr)); send(te);
        Serial.printf("[net] SNTP synced epoch=%lld\n", static_cast<long long>(te.epoch));
      } else { nextSntp = uptimeMs() + kSntpRetryMs; }
    }

    for(int i = 0; i < 2; ++i) {
      const bool due = i == 0 ? due0 : due1;
      if(!due) continue;
      if(!haveValidTime) {
        NetEvent fe = slotEvent(cfg, i, ProviderState::NetworkError); send(fe);
        failures[i] = std::min<uint32_t>(failures[i] + 1, 6);
        nextDue[i] = uptimeMs() + std::min<uint64_t>(1800000ULL, 300000ULL << std::min<uint32_t>(failures[i] - 1, 3));
        Serial.printf("[net] skip provider %d: system time not valid\n", i + 1);
        continue;
      }
      NetEvent fetching = slotEvent(cfg, i, ProviderState::Fetching); send(fetching);
      const uint64_t started = uptimeMs();
      const NetEvent result = fetchProvider(cfg, i);
      send(result);
      const char* who = cfg.slotReady(i) && cfg.slotLabel[i][0] ? cfg.slotLabel[i] : (i == 0 ? "slot0" : "slot1");
      if(result.state == ProviderState::Fresh) {
        failures[i] = 0;
        nextDue[i] = uptimeMs() + static_cast<uint64_t>(cfg.pollSeconds) * 1000ULL;
        Serial.printf("[net] slot%d %s refreshed in %lums: state=Fresh usable=%d (amount shown only on device screen)\n", i, who, static_cast<unsigned long>(uptimeMs() - started), static_cast<int>(result.usable));
      } else if(result.state == ProviderState::AuthError) {
        blocked[i] = true;
        Serial.printf("[net] slot%d %s authentication failed; automatic polling paused until credentials change/manual retry\n", i, who);
      } else {
        failures[i] = std::min<uint32_t>(failures[i] + 1, 6);
        const uint32_t base = result.state == ProviderState::ProtocolError ? 300u : 60u;
        const uint32_t back = std::min<uint32_t>(1800u, base << std::min<uint32_t>(failures[i] - 1, 4));
        nextDue[i] = uptimeMs() + static_cast<uint64_t>(back) * 1000ULL;
        Serial.printf("[net] slot%d %s failed state=%d; retry in %us\n", i, who, static_cast<int>(result.state), static_cast<unsigned>(back));
      }
      vTaskDelay(pdMS_TO_TICKS(200));
    }

    WiFi.disconnect(true); WiFi.mode(WIFI_OFF); wifiLink_.store(0);
    ws.wifiConnected = false; send(ws);
    busy_.store(false);
    vTaskDelay(pdMS_TO_TICKS(500));
  }
}
