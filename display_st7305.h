#pragma once

#include <Arduino.h>
#include <esp_lcd_panel_io.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

// ST7305, 400 x 300, one bit per pixel, landscape.
// Input is LVGL's native I1 buffer: row-major, MSB is the left pixel, bit 1 = white.
class St7305 {
 public:
  bool begin();
  // Returns true if a new frame was sent. The call waits for TE and DMA completion.
  bool show(const uint8_t* lvgl_i1);
  bool ready() const { return ready_; }
  uint32_t frameCount() const { return frame_count_; }
  uint32_t skipCount() const { return skip_count_; }
  uint16_t lastTePeriodMs() const { return te_period_ms_; }

 private:
  static bool IRAM_ATTR onDone(esp_lcd_panel_io_handle_t io, esp_lcd_panel_io_event_data_t* ev, void* ctx);
  static void IRAM_ATTR onTe(void* ctx);
  void sendCommand(uint8_t cmd, const uint8_t* data, size_t len);
  void pack(const uint8_t* src, uint8_t* dst) const;

  esp_lcd_panel_io_handle_t io_ = nullptr;
  SemaphoreHandle_t done_ = nullptr;
  SemaphoreHandle_t te_ = nullptr;
  uint8_t* tx_ = nullptr;       // DMA-capable, internal SRAM
  uint8_t* shown_ = nullptr;    // last frame sent, for memcmp
  bool ready_ = false;
  bool hasShown_ = false;
  bool teWarned_ = false;
  uint32_t frame_count_ = 0;
  uint32_t skip_count_ = 0;
  uint16_t te_period_ms_ = 0;
};
