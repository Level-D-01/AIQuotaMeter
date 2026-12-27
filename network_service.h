#pragma once

#include <Arduino.h>
#include <atomic>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include "app_state.h"
#include "config_store.h"
#include "config.h"

enum class NetEventType : uint8_t { WifiState, TimeSync, Balance, OtaStatus };

struct NetEvent {
  NetEventType type = NetEventType::WifiState;
  bool wifiConfigured = false;
  bool wifiConnected = false;
  int16_t wifiRssi = 0; // dBm from the last connected event (negative; 0 = unavailable)
  int provider = -1; // active card slot 0/1 (not the API provider type after v0.7.0)
  uint8_t kind = kProviderNone; // API provider type of the profile that produced this event
  uint16_t profileId = 0;
  char profileLabel[kProfileLabelMax] = "";
  ProviderState state = ProviderState::Idle;
  bool usable = true;
  int64_t epoch = 0;
  char amount[20] = "";
  char currency[8] = "";
  char updated[16] = "";
  uint32_t configVersion = 0; // stamped by NetworkService; main drops results from superseded configs
  uint8_t otaStage = 0; // OtaStage for OtaStatus events
  uint8_t otaPercent = 0;
};

struct WifiScanEntry {
  char ssid[33]{};
  int16_t rssi = 0;
  uint8_t channel = 0;
  bool secure = true;
};
struct WifiRuntimeStatus {
  bool configured = false;
  char ssid[33]{};
  uint8_t link = 0; // 0 off, 1 connecting, 2 connected
  uint8_t lastResult = 0; // 0 none, 1 connecting, 2 succeeded, 3 failed
  int16_t rssi = 0;
  char ip[20]{};
  bool scanning = false;
  bool scanOk = true;
  uint32_t scanVersion = 0;
};
// The network worker is the only task that starts/stops Wi-Fi or performs TLS.
// It publishes small immutable events to the UI task. It never touches LVGL.
class NetworkService {
 public:
  bool begin(const AppConfig& cfg);
  void reconfigure(const AppConfig& cfg);
  void requestRefresh(uint8_t providerMask);
  bool popEvent(NetEvent& out);
  uint32_t version() const { return configVersion_.load(); }
  // Queues an HTTPS OTA manifest URL. Non-blocking; the worker owns Wi-Fi/TLS/flash.
  bool requestOta(const char* manifestUrl);
  void printOtaStatus();

  // Runs pure parser tests against representative payloads; never touches Wi-Fi or credentials.
  static bool runParserSelfTests();
  bool busy() const { return busy_.load(); }
  // WiFi provisioning helpers. Scan uses the device radio (2.4 GHz, 802.11 b/g/n).
  bool requestWifiScan();
  uint32_t scanVersion() const { return scanVersion_.load(); }
  void markWifiCredentialsChanged();
  void getWifiStatus(WifiRuntimeStatus& status, WifiScanEntry* scans, int maxScans, int& scanCount);

 private:
  static void IRAM_ATTR taskEntry(void* arg);
  void taskLoop();
  void send(const NetEvent& ev);
  bool loadConfig(AppConfig& cfg, uint32_t& version);
  bool connectWifi(const AppConfig& cfg);
  bool syncSntp();
  NetEvent fetchProvider(const AppConfig& cfg, int index);
  NetEvent fetchDeepSeek(const AppConfig& cfg, const char* apiKey);
  NetEvent fetchXixiapi(const AppConfig& cfg, const char* apiKey);
  void runOtaRequest(const AppConfig& cfg, const char* manifestUrl);
  void publishOta(OtaStage stage, uint8_t percent);
  static void otaProgressThunk(void* ctx, OtaStage stage, uint8_t percent);
  uint64_t uptimeMs() const { return static_cast<uint64_t>(esp_timer_get_time() / 1000); }

  QueueHandle_t events_ = nullptr;
  SemaphoreHandle_t cfgLock_ = nullptr;
  TaskHandle_t task_ = nullptr;
  AppConfig config_;
  std::atomic<uint32_t> configVersion_{0};
  uint32_t taskVersion_ = 0; // owned by netTask; stamps events from the config that produced them
  std::atomic<bool> otaRequested_{false};
  std::atomic<bool> otaActive_{false};
  char otaUrl_[cfg::kOtaUrlMax]{};
  std::atomic<uint8_t> otaStage_{0};
  std::atomic<uint8_t> otaPercent_{0};
  uint8_t otaLoggedStage_ = 255; // netTask only
  uint8_t otaLoggedPercent_ = 0; // netTask only
  std::atomic<uint8_t> manualMask_{0};
  std::atomic<bool> busy_{false};
  std::atomic<uint8_t> wifiLink_{0};
  std::atomic<uint8_t> wifiLastResult_{0};
  SemaphoreHandle_t scanLock_ = nullptr;
  char wifiIp_[20]{};
  int16_t wifiRssi_ = 0;
  std::atomic<bool> scanRequested_{false};
  std::atomic<bool> scanInProgress_{false};
  std::atomic<bool> scanOk_{true};
  std::atomic<uint32_t> scanVersion_{0};
  WifiScanEntry scans_[16]{};
  uint8_t scanCount_ = 0;
};
