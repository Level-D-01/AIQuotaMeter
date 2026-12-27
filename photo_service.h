#pragma once

#include <Arduino.h>
#include <cJSON.h>
#include "history_log.h"
#include "ui.h"

// Monochrome photo frame + SD file manager service.
// Frame files are standard 400x300 1-bit BMPs (62-byte header/palette + 300 rows x 52 bytes).
class PhotoService {
 public:
  static constexpr const char* kFramesDir = "/sdcard/ai-dash/frames";
  static constexpr uint32_t kFrameWidth = 400;
  static constexpr uint32_t kFrameHeight = 300;
  static constexpr uint32_t kFrameStride = 50;
  static constexpr uint32_t kBmpRowStride = 52;
  static constexpr uint32_t kBmpBytes = 62 + 52 * 300;
  static constexpr uint32_t kChunkBytes = 384;

  bool begin(HistoryLog* log, Ui* ui);
  void setInterval(uint32_t seconds);
  uint32_t interval() const { return intervalSeconds_; }
  void enter(uint32_t nowMs);
  void service(uint32_t nowMs);
  void previous(uint32_t nowMs);
  void next(uint32_t nowMs);
  void togglePause(uint32_t nowMs);
  bool isActive() const { return active_; }
  bool isPaused() const { return paused_; }
  const char* currentName() const { return current_; }
  uint16_t albumIndex() const { return albumIndex_; }
  uint16_t albumTotal() const { return albumTotal_; }

  // Handles fs.* JSON operations under the shared HistoryLog SD mutex.
  bool handleFsOperation(const char* op, cJSON* req, cJSON* resp, const char** error);

 private:
  enum class LoadResult : uint8_t { Ok, NoSd, Invalid };
  struct UploadSession {
    bool active = false;
    uint32_t sid = 0;
    uint32_t expectedSize = 0;
    uint32_t received = 0;
    uint32_t expectedCrc = 0;
    uint32_t runningCrc = 0;
    uint32_t nextSeq = 0;
    uint32_t touchedMs = 0;
    bool overwrite = false;
    char path[208]{};
    char tmpPath[232]{};
  };
  struct DownloadSession {
    bool active = false;
    uint32_t sid = 0;
    uint64_t size = 0;
    uint32_t touchedMs = 0;
    char path[208]{};
  };

  bool ensureFramesDirLocked();
  void updateAlbumPosition();
  bool findAdjacent(const char* current, bool forward, char* out, size_t cap, bool& anyBmp, bool& sdOk);
  LoadResult loadFrame(const char* name);
  bool validateBmpLocked(const char* path, uint8_t* destination);
  void advance(uint32_t nowMs, bool forward, bool fromEnter = false);
  void abortUpload();
  void abortDownload();
  void abortSessionsUnder(const char* path);
  void markAlbumChanged();

  HistoryLog* log_ = nullptr;
  Ui* ui_ = nullptr;
  uint8_t* frame_ = nullptr;
  bool active_ = false;
  bool paused_ = false;
  bool hasImage_ = false;
  bool reloadCurrent_ = false;
  bool framesDirEnsured_ = false;
  uint32_t intervalSeconds_ = 60;
  uint32_t nextDueMs_ = 0;
  char current_[128]{};
  uint16_t albumIndex_ = 0; // 1-based sorted position among *.bmp names
  uint16_t albumTotal_ = 0;
  UploadSession upload_;
  DownloadSession download_;
};
