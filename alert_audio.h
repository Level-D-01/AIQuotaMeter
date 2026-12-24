#pragma once

#include <Arduino.h>
#include <atomic>
#include <driver/i2c_master.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/task.h>

// Output-only alert tones through the on-board ES8311 and speaker.
// The ES7210 microphone path is never configured or opened. Playback is
// asynchronous and short; PA is enabled only while samples are being sent.
class AlertAudio {
 public:
  enum Pattern : uint8_t { LowBalance = 0, LowRunway = 1, Auth = 2, Stale = 3, PatternCount = 4 };

  bool begin(i2c_master_bus_handle_t i2cBus);
  bool available() const { return available_.load(); }
  uint8_t volume() const { return volume_.load(); }
  void setVolume(uint8_t percent);
  // Queues the latest requested pattern. Returns false only when audio is unavailable.
  bool play(Pattern pattern);
  // Stops the current tone as soon as the audio worker observes the request.
  void stop();
  bool isPlaying() const { return playing_.load(); }
  static bool validPattern(uint8_t p) { return p < PatternCount; }
  static const char* patternName(uint8_t p);

 private:
  static void taskEntry(void* arg);
  void taskLoop();
  bool openOutput();
  void closeOutput();
  bool playPattern(Pattern pattern);
  bool writePcm(const int16_t* samples, size_t frames);
  bool writeSilence(size_t frames);

  std::atomic<bool> available_{false};
  std::atomic<uint8_t> volume_{50};
  std::atomic<bool> playing_{false};
  std::atomic<bool> stopRequested_{false};
  void* tx_{nullptr};
  void* playback_{nullptr};
  void* gpioIf_{nullptr};
  void* ctrlIf_{nullptr};
  void* dataIf_{nullptr};
  void* codecIf_{nullptr};
  QueueHandle_t queue_{nullptr};
  TaskHandle_t task_{nullptr};
};
