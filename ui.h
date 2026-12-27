#pragma once

#include <Arduino.h>
#include "app_state.h"
#include "config.h"
#include <lvgl.h>

class St7305;
class SegRun;
class SegView;

enum class SettingsAction : uint8_t { None, ToggleAnimations, ToggleLanguage, TimezonePlus, TimezoneMinus, PollNext, TogglePhotoUi };
enum class PhotoStatus : uint8_t { Loading, Empty, NoCard, Invalid, Error };

class Ui {
 public:
  bool begin(St7305* panel);
  // Applies the snapshot. Only changed LVGL properties are written.
  void update(const AppModel& model);
  void tick(uint32_t nowMs);
  // Returns true when the key changed focus or queued a manual refresh.
  bool handleKey(KeyEvent ev);
  bool takeRefreshRequest(bool all);
  SettingsAction takeSettingsAction();
  bool takeClearCredentialsRequest();
  // Debug-only: current 400x300 I1 LVGL canvas (row-major, MSB left, 1=white).
  const uint8_t* frameData() const { return drawBuf_ + 8; }
  bool focusDeepSeek() const { return focus_ == 0; }
  bool focusXixi() const { return focus_ == 1; }
  bool focusEnvironment() const { return focus_ == 2; }
  bool isEnvironmentPage() const { return page_ == Page::Environment; }
  bool isPhotoPage() const { return page_ == Page::Photo; }
  // True only while the raw monochrome frame owns the panel; LVGL flushing must be paused.
  bool isPhotoImageMode() const { return photoImageMode_; }
  void showPhotoPage();
  void leavePhoto();
  void showPhotoStatus(PhotoStatus status, const char* detail = nullptr);
  void showPhotoImage(const uint8_t* i1, bool paused, uint16_t albumIndex = 0, uint16_t albumTotal = 0);
  bool takeEnterPhotoRequest() { const bool v = enterPhotoRequest_; enterPhotoRequest_ = false; return v; }
  bool takePhotoPrevRequest() { const bool v = photoPrevRequest_; photoPrevRequest_ = false; return v; }
  bool takePhotoNextRequest() { const bool v = photoNextRequest_; photoNextRequest_ = false; return v; }
  bool takePhotoPauseRequest() { const bool v = photoPauseRequest_; photoPauseRequest_ = false; return v; }
  bool takeEnvironmentReloadRequest() { const bool v = envReloadRequested_; envReloadRequested_ = false; return v; }
  // Serial/account manager changed persisted config; main reloads AppConfig/model next loop.
  void notifyConfigReload() { configReloadRequested_ = true; }
  bool takeConfigReloadRequest() { const bool v = configReloadRequested_; configReloadRequested_ = false; return v; }

 private:
  static void flushCb(lv_display_t* disp, const lv_area_t* area, uint8_t* px_map);
  enum class Page : uint8_t { Dashboard, Detail, Environment, Settings, Photo };
  enum class PhotoContent : uint8_t { None, Image, Status };
  void buildUi();
  void buildDetailUi();
  void buildEnvironmentUi();
  void showEnvironment();
  void updateEnvironment(const AppModel& m);
  void showDashboard();
  void showDetail(int index);
  void updateDetail(const AppModel& m);
  void setDetailNotice(const char* text, uint32_t durationMs);
  void buildSettingsUi();
  void buildPhotoUi();
  void buildPhotoInfoUi();
  void applyPhotoContent();
  void renderRawPhotoImage();
  void renderRawPhotoStatus();
  void renderInfoPhotoImage();
  void renderInfoPhotoStatus();
  void showPhotoInfoRootOnly();
  void updatePhotoInfo();
  void photoStatusText(PhotoStatus status, const char* detail, const char*& title, const char*& body) const;
  void showSettings();
  void updateSettings(const AppModel& m);
  void finishEntrance();
  const char* L(const char* zh, const char* en) const { return language_ == 1 ? en : zh; }
  static lv_obj_t* makeLabel(lv_obj_t* parent, const char* text, const lv_font_t* font, int x, int y);
  static lv_obj_t* makeRule(lv_obj_t* parent, int x, int y, int w, int h);
  static void setTextIfChanged(lv_obj_t* label, char* last, size_t cap, const char* value);
  void updateBalanceCard(int index, const BalanceModel& b, uint8_t provider, const char* alias, int16_t tzMinutes, const SlotGuardModel& guard);
  void formatGuardSummary(const SlotGuardModel& g, char* out, size_t cap) const;
  void formatGuardTrend(const SlotGuardModel& g, char* out, size_t cap) const;
  void slotTitle(uint8_t provider, const char* alias, char* out, size_t cap) const;
  void updateFocusStyle();
  void startEntranceAnimation(uint32_t nowMs);
  void stepEntranceAnimation(uint32_t nowMs);
  const char* stateText(ProviderState s) const;

  St7305* panel_ = nullptr;
  lv_display_t* display_ = nullptr;
  alignas(4) uint8_t drawBuf_[cfg::kFrameBytes + 8]{};
  SegRun* time_ = nullptr;
  lv_obj_t* brandLabel_ = nullptr;
  lv_obj_t* wifiLabel_ = nullptr;
  lv_obj_t* dateLabel_ = nullptr;
  lv_obj_t* weekLabel_ = nullptr;
  lv_obj_t* tempLabel_ = nullptr;
  lv_obj_t* humLabel_ = nullptr;
  lv_obj_t* card_[2]{};
  lv_obj_t* balanceTitle_[2]{};
  lv_obj_t* balanceValue_[2]{};
  SegView* balanceSeg_[2]{};
  lv_obj_t* balanceCurrency_[2]{};
  lv_obj_t* balanceFooter_[2]{};
  lv_obj_t* envFocusBox_ = nullptr;
  lv_obj_t* hintLabel_ = nullptr;
  lv_obj_t* hint2Label_ = nullptr;
  int focus_ = 0;
  bool refreshOne_[2]{};
  bool refreshAll_ = false;
  bool timeDrawn_ = false;
  int lastHour_ = -1, lastMinute_ = -1, lastSecond_ = -1;
  bool lastTimeValid_ = false;
  char lastWifi_[64]{};
  char lastBrand_[24]{};
  char lastHint2_[40]{};
  char lastDate_[24]{};
  char lastWeek_[12]{};
  char lastTemp_[24]{};
  char lastHum_[24]{};
  char lastVal_[2][24]{};
  char lastBalanceTitle_[2][32]{};
  char lastSegAmount_[2][16]{};
  char lastCurrency_[2][16]{};
  char lastFooter_[2][48]{};
  bool entrancePending_ = false;
  uint32_t entranceStartMs_ = 0;
  bool entranceRunning_ = false;
  uint32_t hintUntilMs_ = 0;
  bool hintIsTransient_ = false;
  lv_obj_t* rules_[2]{};

  // Detail view. Dashboard objects stay allocated and hidden while this page is shown.
  Page page_ = Page::Dashboard;
  int detailView_ = 0;
  lv_obj_t* detailRoot_ = nullptr;
  lv_obj_t* detailTitle_ = nullptr;
  lv_obj_t* detailTag_ = nullptr;
  lv_obj_t* detailCaption_ = nullptr;
  SegRun* detailAmountSeg_ = nullptr;
  lv_obj_t* detailNoValue_ = nullptr;
  lv_obj_t* detailCurrency_ = nullptr;
  lv_obj_t* detailState_ = nullptr;
  lv_obj_t* detailSource_ = nullptr;
  lv_obj_t* detailLast_ = nullptr;
  lv_obj_t* detailNote_ = nullptr;
  lv_obj_t* detailGuard_ = nullptr;
  lv_obj_t* detailNoticeLabel_ = nullptr;
  lv_obj_t* detailHintLeft_ = nullptr;
  lv_obj_t* detailHintRight_ = nullptr;
  char detailNotice_[24]{};
  uint32_t detailNoticeUntilMs_ = 0;
  char lastDetailTitle_[28]{};
  char lastDetailTag_[20]{};
  char lastDetailCaption_[20]{};
  char lastDetailCurrency_[12]{};
  char lastDetailNoValue_[20]{};
  char lastDetailAmount_[16]{};
  char lastDetailState_[36]{};
  char lastDetailSource_[52]{};
  char lastDetailLast_[40]{};
  char lastDetailNote_[56]{};
  char lastDetailGuard_[160]{};
  char lastDetailNotice_[24]{};
  char lastDetailHintLeft_[48]{};
  char lastDetailHintRight_[48]{};

  // Environment history page: big clock, two curves, paged log viewer.
  static constexpr int kEnvPlotMax = 140;
  lv_obj_t* envRoot_ = nullptr;
  lv_obj_t* envTitle_ = nullptr;
  lv_obj_t* envTag_ = nullptr;
  lv_obj_t* envDate_ = nullptr;
  lv_obj_t* envTempCaption_ = nullptr;
  lv_obj_t* envHumCaption_ = nullptr;
  SegView* envClockSeg_ = nullptr;
  SegView* envTempSeg_ = nullptr;
  SegView* envHumSeg_ = nullptr;
  lv_obj_t* envTempInfo_ = nullptr;
  lv_obj_t* envHumInfo_ = nullptr;
  lv_obj_t* envAxisStart_ = nullptr;
  lv_obj_t* envAxisEnd_ = nullptr;
  lv_obj_t* envLogTitle_ = nullptr;
  lv_obj_t* envLogRow_[3]{};
  lv_obj_t* envHintLeft_ = nullptr;
  lv_obj_t* envHintRight_ = nullptr;
  lv_obj_t* envTempPlot_ = nullptr;
  lv_obj_t* envHumPlot_ = nullptr;
  lv_obj_t* envTempLine_ = nullptr;
  lv_obj_t* envHumLine_ = nullptr;
  lv_point_precise_t envTempPts_[kEnvPlotMax]{};
  lv_point_precise_t envHumPts_[kEnvPlotMax]{};
  char lastEnvTitle_[24]{};
  char lastEnvTag_[32]{};
  char lastEnvDate_[32]{};
  char lastEnvTempCaption_[20]{};
  char lastEnvHumCaption_[20]{};
  char lastEnvTempInfo_[48]{};
  char lastEnvHumInfo_[48]{};
  char lastEnvAxisStart_[16]{};
  char lastEnvAxisEnd_[16]{};
  char lastEnvLogTitle_[64]{};
  char lastEnvLogRow_[3][64]{};
  char lastEnvHintLeft_[48]{};
  char lastEnvHintRight_[48]{};
  int envRangeIdx_ = 0;
  uint16_t envLogPage_ = 0;
  bool envDirty_ = true;
  bool envReloadRequested_ = false;
  bool configReloadRequested_ = false;
  bool cardTitleChanged_ = false;
  uint16_t envSeenCount_ = 0xffff;
  uint32_t envSeenFirst_ = 0, envSeenLast_ = 0;
  uint8_t envSeenRange_ = 0xff, envSeenLang_ = 0xff;
  uint16_t envSeenPage_ = 0xffff;

  // Settings page and persisted display preferences mirrored from AppModel.
  uint8_t language_ = 0;
  bool animationsEnabled_ = true;
  int16_t tzOffsetMinutes_ = 480;
  uint32_t pollSeconds_ = 900;
  OtaStage otaStage_ = OtaStage::Idle;
  char lastOtaHint_[48]{};
  int settingsSel_ = 0;
  bool settingsConfirm_ = false;
  SettingsAction settingsAction_ = SettingsAction::None;
  bool clearCredentialsRequest_ = false;
  char settingsNotice_[80]{};
  lv_obj_t* settingsRoot_ = nullptr;
  lv_obj_t* settingsTitle_ = nullptr;
  lv_obj_t* settingsTag_ = nullptr;
  lv_obj_t* settingsRow_[7]{};
  lv_obj_t* settingsLabel_[7]{};
  lv_obj_t* settingsValue_[7]{};
  lv_obj_t* settingsHelp_ = nullptr;
  lv_obj_t* settingsHintLeft_ = nullptr;
  lv_obj_t* settingsHintRight_ = nullptr;
  lv_obj_t* settingsConfirmBox_ = nullptr;
  lv_obj_t* settingsConfirmTitle_ = nullptr;
  lv_obj_t* settingsConfirmLine1_ = nullptr;
  lv_obj_t* settingsConfirmLine2_ = nullptr;
  lv_obj_t* settingsConfirmHint_ = nullptr;
  char lastSettingsTitle_[24]{};
  char lastSettingsTag_[24]{};
  char lastSettingsLabel_[7][28]{};
  char lastSettingsValue_[7][32]{};
  char lastSettingsHelp_[100]{};
  char lastSettingsHintLeft_[48]{};
  char lastSettingsHintRight_[40]{};
  char lastSettingsConfirmTitle_[48]{};
  char lastSettingsConfirmLine1_[80]{};
  char lastSettingsConfirmLine2_[80]{};
  char lastSettingsConfirmHint_[64]{};

  // First-level Photo Frame page. Mode 0 renders the original raw 1-bit full-screen
  // image directly to the panel (LVGL flushing paused). Mode 1 renders a composed
  // LVGL page with a top clock/lunar bar, left temperature/humidity column and a
  // 328x246 canvas containing the whole 400x300 source at 0.82x center-sampled
  // nearest-neighbour (chosen over box-average/error-diffusion for crisp 1-bit text).
  lv_obj_t* photoRoot_ = nullptr;
  lv_obj_t* photoTitle_ = nullptr;
  lv_obj_t* photoTag_ = nullptr;
  lv_obj_t* photoHeadline_ = nullptr;
  lv_obj_t* photoDetail_ = nullptr;
  lv_obj_t* photoHint_ = nullptr;
  lv_obj_t* photoInfoRoot_ = nullptr;
  lv_obj_t* photoInfoClock_ = nullptr;
  lv_obj_t* photoInfoDate_ = nullptr;
  lv_obj_t* photoInfoLunar_ = nullptr;
  lv_obj_t* photoInfoIcons_[5]{};
  lv_obj_t* photoInfoValues_[5]{};
  lv_obj_t* photoInfoCanvas_ = nullptr;
  lv_obj_t* photoInfoPause_ = nullptr;
  lv_obj_t* photoInfoErrTitle_ = nullptr;
  lv_obj_t* photoInfoErrDetail_ = nullptr;
  uint8_t* photoInfoCanvasAlloc_ = nullptr;
  uint8_t* photoInfoCanvasBuf_ = nullptr;
  uint32_t photoInfoCanvasStride_ = 0;
  uint8_t* photoInfoIconAlloc_ = nullptr;
  uint8_t* photoInfoIconBufs_[5]{};
  int16_t photoInfoIconKey_[5]{-1, -1, -1, -1, -1};
  bool photoImageMode_ = false;
  uint8_t photoUiMode_ = 0;
  PhotoContent photoContent_ = PhotoContent::None;
  PhotoStatus photoLastStatus_ = PhotoStatus::Loading;
  char photoStatusDetail_[128]{};
  const uint8_t* photoFrame_ = nullptr;
  bool photoPaused_ = false;
  bool photoClockValid_ = false;
  int16_t photoYear_ = 0;
  uint8_t photoMonth_ = 0, photoDay_ = 0, photoHour_ = 0, photoMinute_ = 0, photoSecond_ = 0;
  int8_t photoWeekday_ = 0;
  bool photoEnvValid_ = false;
  float photoTempC_ = 0.0f, photoHumidity_ = 0.0f;
  bool photoBatteryValid_ = false;
  int photoBatteryPercent_ = -1;
  bool photoWifiConfigured_ = false;
  int16_t photoWifiLastRssi_ = 0;
  uint16_t photoAlbumIndex_ = 0, photoAlbumTotal_ = 0;
  char lastPhotoInfoClock_[16]{};
  char lastPhotoInfoDate_[40]{};
  char lastPhotoInfoLunar_[48]{};
  char lastPhotoInfoValues_[5][24]{};
  bool enterPhotoRequest_ = false;
  bool photoPrevRequest_ = false;
  bool photoNextRequest_ = false;
  bool photoPauseRequest_ = false;
};
