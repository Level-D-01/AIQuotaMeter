#pragma once

#include <Arduino.h>
#include "config_store.h"
#include "network_service.h"
#include "board.h"
#include "ui.h"
#include "history_log.h"
#include "alert_audio.h"
#include "balance_guard.h"

class PhotoService;

// Minimal USB CDC console for first-boot provisioning. Commands contain only URL-encoded
// argument text, never raw secrets in logs or source. See README for the commands.
class SerialConsole {
 public:
  void begin(ConfigStore* store, NetworkService* net, Board* board, Ui* ui, HistoryLog* log = nullptr, PhotoService* photo = nullptr, AlertAudio* audio = nullptr, guardlogic::BalanceGuard* guard = nullptr);
  void poll();
  void printHelp();

 private:
  void dispatch(char* line);
  void notifyConfigChanged();
  void handleProtocol(char* json);
  static bool decode(const char* in, char* out, size_t cap);
  char line_[1024]{};
  size_t len_ = 0;
  bool overflow_ = false;
  ConfigStore* store_ = nullptr;
  NetworkService* net_ = nullptr;
  Board* board_ = nullptr;
  Ui* ui_ = nullptr;
  HistoryLog* log_ = nullptr;
  PhotoService* photo_ = nullptr;
  AlertAudio* audio_ = nullptr;
  guardlogic::BalanceGuard* guard_ = nullptr;
};
