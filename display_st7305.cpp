// SPDX-License-Identifier: MPL-2.0
// Portions of the ST7305 initialization values, timing guidance and 2x4 pixel-block layout
// are adapted from QuotaFrame (https://github.com/eMUQI/QuotaFrame), target waveshare_rlcd_42,
// Copyright the QuotaFrame contributors, under MPL-2.0. QuotaFrame in turn credits the
// Waveshare factory driver (Apache-2.0, Copyright 2026 Waveshare). See THIRD_PARTY_NOTICES.md.
#include "display_st7305.h"
#include "config.h"

#include <cstring>
#include <driver/gpio.h>
#include <driver/spi_master.h>
#include <esp_heap_caps.h>
#include <esp_log.h>
#include <esp_timer.h>

namespace {
constexpr const char* TAG = "st7305";
constexpr spi_host_device_t kSpiHost = SPI3_HOST;
constexpr uint8_t kColumns[] = {0x12, 0x2a};
constexpr uint8_t kRows[] = {0x00, 0xc7};
constexpr TickType_t kTeTimeout = pdMS_TO_TICKS(100);
constexpr TickType_t kDmaTimeout = pdMS_TO_TICKS(200);

struct InitCommand {
  uint8_t cmd;
  uint8_t size;
  uint8_t data[10];
  uint16_t delayMs;
};

// Controller initialization follows the Waveshare Arduino factory driver, with the
// timing values used by QuotaFrame's hardware-tested RLCD 4.2 target.
constexpr InitCommand kInit[] = {
    {0xd6, 2, {0x17, 0x02}, 0},                                     // NVM load
    {0xd1, 1, {0x01}, 0},                                           // booster
    {0xc0, 2, {0x11, 0x04}, 0},                                     // gate voltage
    {0xc1, 4, {0x41, 0x41, 0x41, 0x41}, 0},                         // VSHP
    {0xc2, 4, {0x19, 0x19, 0x19, 0x19}, 0},                         // VSLP
    {0xc4, 4, {0x41, 0x41, 0x41, 0x41}, 0},                         // VSHN
    {0xc5, 4, {0x19, 0x19, 0x19, 0x19}, 0},                         // VSLN
    {0xd8, 2, {0xa6, 0xe9}, 0},                                     // oscillator
    {0xb2, 1, {0x05}, 0},                                           // frame rate
    {0xb3, 10, {0xe5, 0xf6, 0x05, 0x46, 0x77, 0x77, 0x77, 0x77, 0x76, 0x45}, 0},
    {0xb4, 8, {0x05, 0x46, 0x77, 0x77, 0x77, 0x77, 0x76, 0x45}, 0},
    {0x62, 3, {0x32, 0x03, 0x1f}, 0},
    {0xb7, 1, {0x13}, 0},
    {0xb0, 1, {0x64}, 0},                                           // 400 gate lines? see factory init
    {0x11, 0, {}, 200},                                            // sleep out
    {0xc9, 1, {0x00}, 0},
    {0x36, 1, {0x48}, 0},
    {0x3a, 1, {0x11}, 0},
    {0xb9, 1, {0x20}, 0},
    {0xb8, 1, {0x29}, 0},
    {0x21, 0, {}, 0},
    {0x2a, 2, {0x12, 0x2a}, 0},
    {0x2b, 2, {0x00, 0xc7}, 0},
    {0x35, 1, {0x00}, 0},                                          // TE on
    {0xd0, 1, {0xff}, 0},
    {0x38, 0, {}, 0},                                              // high power mode, ~16 Hz
    {0x29, 0, {}, 0},                                              // display on
};
} // namespace

bool IRAM_ATTR St7305::onDone(esp_lcd_panel_io_handle_t, esp_lcd_panel_io_event_data_t*, void* ctx) {
  BaseType_t woken = pdFALSE;
  xSemaphoreGiveFromISR(static_cast<St7305*>(ctx)->done_, &woken);
  return woken == pdTRUE;
}

void IRAM_ATTR St7305::onTe(void* ctx) {
  BaseType_t woken = pdFALSE;
  xSemaphoreGiveFromISR(static_cast<St7305*>(ctx)->te_, &woken);
  if(woken) portYIELD_FROM_ISR();
}

void St7305::sendCommand(uint8_t cmd, const uint8_t* data, size_t len) {
  esp_err_t err = esp_lcd_panel_io_tx_param(io_, cmd, len ? data : nullptr, len);
  if(err != ESP_OK) ESP_LOGW(TAG, "command 0x%02x failed: %s", cmd, esp_err_to_name(err));
}

bool St7305::begin() {
  if(ready_) return true;
  tx_ = static_cast<uint8_t*>(heap_caps_malloc(cfg::kFrameBytes, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL));
  shown_ = static_cast<uint8_t*>(heap_caps_malloc(cfg::kFrameBytes, MALLOC_CAP_DEFAULT));
  done_ = xSemaphoreCreateBinary();
  te_ = xSemaphoreCreateBinary();
  if(!tx_ || !shown_ || !done_ || !te_) {
    ESP_LOGE(TAG, "out of memory (tx=%p shown=%p)", tx_, shown_);
    return false;
  }
  xSemaphoreGive(done_);

  esp_err_t err = gpio_set_direction(static_cast<gpio_num_t>(cfg::kLcdRst), GPIO_MODE_OUTPUT);
  if(err != ESP_OK) { ESP_LOGE(TAG, "reset gpio: %s", esp_err_to_name(err)); return false; }
  gpio_set_level(static_cast<gpio_num_t>(cfg::kLcdRst), 1);
  vTaskDelay(pdMS_TO_TICKS(50));
  gpio_set_level(static_cast<gpio_num_t>(cfg::kLcdRst), 0);
  vTaskDelay(pdMS_TO_TICKS(20));
  gpio_set_level(static_cast<gpio_num_t>(cfg::kLcdRst), 1);
  vTaskDelay(pdMS_TO_TICKS(50));

  spi_bus_config_t bus{};
  bus.mosi_io_num = cfg::kLcdMosi;
  bus.miso_io_num = -1;
  bus.sclk_io_num = cfg::kLcdSck;
  bus.quadwp_io_num = -1;
  bus.quadhd_io_num = -1;
  bus.max_transfer_sz = cfg::kFrameBytes;
  err = spi_bus_initialize(kSpiHost, &bus, SPI_DMA_CH_AUTO);
  if(err != ESP_OK) { ESP_LOGE(TAG, "spi init: %s", esp_err_to_name(err)); return false; }

  esp_lcd_panel_io_spi_config_t io{};
  io.dc_gpio_num = cfg::kLcdDc;
  io.cs_gpio_num = cfg::kLcdCs;
  io.pclk_hz = cfg::kLcdSpiHz;
  io.lcd_cmd_bits = 8;
  io.lcd_param_bits = 8;
  io.spi_mode = 0;
  io.trans_queue_depth = 4;
  io.on_color_trans_done = onDone;
  io.user_ctx = this;
  err = esp_lcd_new_panel_io_spi(static_cast<esp_lcd_spi_bus_handle_t>(kSpiHost), &io, &io_);
  if(err != ESP_OK) { ESP_LOGE(TAG, "panel io: %s", esp_err_to_name(err)); return false; }

  for(const auto& c : kInit) {
    sendCommand(c.cmd, c.size ? c.data : nullptr, c.size);
    if(c.delayMs) vTaskDelay(pdMS_TO_TICKS(c.delayMs));
  }

  gpio_config_t te{};
  te.pin_bit_mask = 1ULL << cfg::kLcdTe;
  te.mode = GPIO_MODE_INPUT;
  te.pull_up_en = GPIO_PULLUP_ENABLE;
  te.intr_type = GPIO_INTR_POSEDGE;
  err = gpio_config(&te);
  if(err != ESP_OK) { ESP_LOGE(TAG, "te config: %s", esp_err_to_name(err)); return false; }
  err = gpio_install_isr_service(0);
  if(err != ESP_OK && err != ESP_ERR_INVALID_STATE) { ESP_LOGE(TAG, "isr service: %s", esp_err_to_name(err)); return false; }
  err = gpio_isr_handler_add(static_cast<gpio_num_t>(cfg::kLcdTe), onTe, this);
  if(err != ESP_OK) { ESP_LOGE(TAG, "te handler: %s", esp_err_to_name(err)); return false; }

  // Measure the actual TE interval once; this is useful bring-up evidence.
  xSemaphoreTake(te_, 0);
  if(xSemaphoreTake(te_, pdMS_TO_TICKS(160)) == pdTRUE) {
    const int64_t t0 = esp_timer_get_time();
    if(xSemaphoreTake(te_, pdMS_TO_TICKS(160)) == pdTRUE) {
      const int64_t dt = esp_timer_get_time() - t0;
      te_period_ms_ = static_cast<uint16_t>((dt + 500) / 1000);
    }
  }
  ready_ = true;
  ESP_LOGI(TAG, "ready; frame=%u bytes, TE~%u ms", static_cast<unsigned>(cfg::kFrameBytes), static_cast<unsigned>(te_period_ms_));
  return true;
}

void St7305::pack(const uint8_t* src, uint8_t* dst) const {
  memset(dst, 0, cfg::kFrameBytes);
  // QuotaFrame's hardware-tested controller layout: a byte is a 2-column x 4-row block,
  // counted from the bottom edge. Bit 7 is the bottom-left pixel of that block.
  // LVGL I1 is row-major, MSB left, and 1 means white; the controller also uses 1=white.
  for(int y = 0; y < cfg::kScreenH; ++y) {
    const int inverse = cfg::kScreenH - 1 - y;
    const int block = inverse >> 2;
    const int row = inverse & 3;
    const uint8_t* p = src + y * (cfg::kScreenW / 8);
    for(int x = 0; x < cfg::kScreenW; ++x) {
      if(p[x >> 3] & (0x80 >> (x & 7))) {
        dst[(x >> 1) * (cfg::kScreenH / 4) + block] |= static_cast<uint8_t>(0x80 >> ((row << 1) | (x & 1)));
      }
    }
  }
}

bool St7305::show(const uint8_t* lvgl_i1) {
  if(!ready_ || !lvgl_i1) return false;
  if(xSemaphoreTake(done_, kDmaTimeout) != pdTRUE) {
    ESP_LOGW(TAG, "previous DMA transfer did not finish");
    return false;
  }
  pack(lvgl_i1, tx_);
  if(hasShown_ && memcmp(tx_, shown_, cfg::kFrameBytes) == 0) {
    ++skip_count_;
    xSemaphoreGive(done_);
    return false;
  }
  xSemaphoreTake(te_, 0);
  const bool synced = xSemaphoreTake(te_, kTeTimeout) == pdTRUE;
  if(!synced && !teWarned_) {
    teWarned_ = true;
    ESP_LOGW(TAG, "TE edge not seen; sending unsynchronised");
  } else if(synced) {
    teWarned_ = false;
  }
  sendCommand(0x2a, kColumns, sizeof(kColumns));
  sendCommand(0x2b, kRows, sizeof(kRows));
  esp_err_t err = esp_lcd_panel_io_tx_color(io_, 0x2c, tx_, cfg::kFrameBytes);
  if(err != ESP_OK) {
    ESP_LOGE(TAG, "frame tx: %s", esp_err_to_name(err));
    xSemaphoreGive(done_);
    return false;
  }
  const bool completed = xSemaphoreTake(done_, kDmaTimeout) == pdTRUE;
  // The callback gives the semaphore. Put it back so that the next show() can take it.
  if(completed) xSemaphoreGive(done_);
  if(!completed) { ESP_LOGW(TAG, "DMA completion timeout"); return false; }
  memcpy(shown_, tx_, cfg::kFrameBytes);
  hasShown_ = true;
  ++frame_count_;
  return true;
}
