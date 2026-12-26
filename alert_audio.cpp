#include "alert_audio.h"
#include "config.h"

#include <cmath>
#include <cstring>
#include <driver/gpio.h>
#include <driver/i2s_tdm.h>
#include "src/esp_codec_dev/include/esp_codec_dev.h"
#include "src/esp_codec_dev/include/esp_codec_dev_defaults.h"

namespace {
constexpr float kPi = 3.14159265358979323846f;
constexpr int16_t kPeak = 11500; // ~0.35 FS: audible but gentle for the small speaker
struct Note { uint16_t freq; uint16_t ms; };
constexpr Note kLow[] = { {659,180}, {0,55}, {494,300} };
constexpr Note kRunway[] = { {784,155}, {0,50}, {659,155}, {0,50}, {523,300} };
constexpr Note kAuth[] = { {988,115}, {0,55}, {988,115}, {0,55}, {988,115}, {0,55}, {1175,190} };
constexpr Note kStale[] = { {440,230}, {0,100}, {349,340} };
constexpr size_t kChunkFrames = 128; // stereo 16-bit = 512 B; keeps task stack small

void paOff() {
  gpio_set_level(static_cast<gpio_num_t>(cfg::kAudioPaPin), 0);
}
} // namespace

const char* AlertAudio::patternName(uint8_t p) {
  switch(p) { case LowBalance: return "low"; case LowRunway: return "runway"; case Auth: return "auth"; case Stale: return "stale"; default: return "unknown"; }
}

void AlertAudio::setVolume(uint8_t percent) {
  if(percent > 100) percent = 100;
  volume_.store(percent);
}

bool AlertAudio::writePcm(const int16_t* samples, size_t frames) {
  esp_codec_dev_handle_t dev = static_cast<esp_codec_dev_handle_t>(playback_);
  if(!dev) return false;
  const int len = static_cast<int>(frames * 2 * sizeof(int16_t));
  const int ret = esp_codec_dev_write(dev, const_cast<int16_t*>(samples), len);
  if(ret != ESP_CODEC_DEV_OK) { Serial.printf("[audio] write failed ret=%d\n", ret); return false; }
  return true;
}

bool AlertAudio::writeSilence(size_t frames) {
  int16_t zero[kChunkFrames * 2]{};
  while(frames > 0) {
    const size_t n = frames < kChunkFrames ? frames : kChunkFrames;
    if(!writePcm(zero, n)) return false;
    frames -= n;
  }
  return true;
}

bool AlertAudio::openOutput() {
  esp_codec_dev_handle_t dev = static_cast<esp_codec_dev_handle_t>(playback_);
  if(!dev) return false;
  esp_codec_dev_sample_info_t fs{};
  fs.sample_rate = cfg::kAudioSampleRate; fs.channel = 2; fs.bits_per_sample = 16;
  const int ret = esp_codec_dev_open(dev, &fs);
  if(ret != ESP_CODEC_DEV_OK) { Serial.printf("[audio] open failed ret=%d\n", ret); return false; }
  return true;
}

void AlertAudio::closeOutput() {
  esp_codec_dev_handle_t dev = static_cast<esp_codec_dev_handle_t>(playback_);
  if(dev) esp_codec_dev_close(dev);
  paOff();
}

bool AlertAudio::playPattern(Pattern pattern) {
  const uint8_t vol = volume_.load();
  if(vol == 0) return true; // logical mute; do not enable the PA at all
  if(!openOutput()) return false;
  bool ok = true;
  // Open at the previous stored volume (normally zero) and let DMA establish clocks.
  ok = ok && writeSilence(kChunkFrames);
  esp_codec_dev_handle_t dev = static_cast<esp_codec_dev_handle_t>(playback_);
  // Map logical 1..100% to codec 50..100%, reserving the quiet lower half.
  const int hwVol = 50 + (static_cast<int>(vol) * 50 + 50) / 100;
  if(ok) ok = esp_codec_dev_set_out_vol(dev, hwVol) == ESP_CODEC_DEV_OK;

  const Note* notes = kLow; size_t count = sizeof(kLow) / sizeof(kLow[0]);
  if(pattern == LowRunway) { notes = kRunway; count = sizeof(kRunway) / sizeof(kRunway[0]); }
  else if(pattern == Auth) { notes = kAuth; count = sizeof(kAuth) / sizeof(kAuth[0]); }
  else if(pattern == Stale) { notes = kStale; count = sizeof(kStale) / sizeof(kStale[0]); }

  int16_t buf[kChunkFrames * 2]{};
  double phase = 0.0;
  for(size_t ni = 0; ok && ni < count; ++ni) {
    const uint32_t total = static_cast<uint32_t>(cfg::kAudioSampleRate) * notes[ni].ms / 1000u;
    const uint32_t fade = notes[ni].freq ? static_cast<uint32_t>(cfg::kAudioSampleRate) * 14 / 1000u : 0;
    uint32_t done = 0;
    while(ok && done < total) {
      if(stopRequested_.load()) { ok = false; break; }
      const size_t n = static_cast<size_t>((total - done) < kChunkFrames ? (total - done) : kChunkFrames);
      for(size_t i = 0; i < n; ++i) {
        int16_t sample = 0;
        if(notes[ni].freq) {
          float env = 1.0f;
          if(fade > 0) {
            const uint32_t idx = done + static_cast<uint32_t>(i);
            if(idx < fade) env = static_cast<float>(idx) / static_cast<float>(fade);
            else if(total - idx < fade) env = static_cast<float>(total - idx) / static_cast<float>(fade);
          }
          sample = static_cast<int16_t>(lrintf(sinf(static_cast<float>(phase)) * static_cast<float>(kPeak) * env));
          phase += 2.0 * static_cast<double>(kPi) * static_cast<double>(notes[ni].freq) / static_cast<double>(cfg::kAudioSampleRate);
          if(phase > 2.0 * static_cast<double>(kPi)) phase -= 2.0 * static_cast<double>(kPi);
        }
        buf[i * 2] = sample; buf[i * 2 + 1] = sample;
      }
      ok = writePcm(buf, n);
      done += static_cast<uint32_t>(n);
    }
    phase = 0.0;
  }
  // Mute before releasing the PA so a queued/next tone cannot pop.
  if(dev && esp_codec_dev_set_out_vol(dev, 0) != ESP_CODEC_DEV_OK) ok = false;
  if(ok || stopRequested_.load()) writeSilence(kChunkFrames);
  closeOutput();
  return ok;
}

void AlertAudio::taskLoop() {
  uint8_t p = 0;
  for(;;) {
    if(xQueueReceive(queue_, &p, portMAX_DELAY) != pdTRUE) continue;
    if(stopRequested_.load() || !validPattern(p)) continue;
    playing_.store(true);
    const bool ok = playPattern(static_cast<Pattern>(p));
    playing_.store(false);
    if(!ok && !stopRequested_.load()) Serial.printf("[audio] pattern %s failed\n", patternName(p));
  }
}

void AlertAudio::taskEntry(void* arg) { static_cast<AlertAudio*>(arg)->taskLoop(); }

bool AlertAudio::begin(i2c_master_bus_handle_t i2cBus) {
  if(available_.load()) return true;
  if(!i2cBus) { Serial.println("[audio] no shared I2C bus"); return false; }
  // Keep the PA off from the earliest possible moment.
  gpio_config_t io{}; io.mode = GPIO_MODE_OUTPUT; io.pin_bit_mask = 1ULL << cfg::kAudioPaPin; gpio_config(&io); paOff();

  i2s_chan_handle_t tx = nullptr;
  i2s_chan_config_t chan = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_AUTO, I2S_ROLE_MASTER);
  chan.auto_clear = true;
  // Alert tones are short and only one TX stereo pair is used. The ESP-IDF default
  // TDM channel reserves 6 x 240 32-bit-slot frames (~23 KB internal DMA). Keep a
  // much smaller ring (~3.8 KB) so Wi-Fi TLS retains enough internal heap.
  chan.dma_desc_num = 3;
  chan.dma_frame_num = 160;
  esp_err_t err = i2s_new_channel(&chan, &tx, nullptr);
  if(err != ESP_OK || !tx) { Serial.printf("[audio] i2s_new_channel err=%d\n", static_cast<int>(err)); return false; }
  i2s_tdm_config_t tdm{};
  const i2s_tdm_clk_config_t tdmClk = I2S_TDM_CLK_DEFAULT_CONFIG(cfg::kAudioSampleRate);
  tdm.clk_cfg = tdmClk;
  const i2s_tdm_slot_config_t tdmSlot = I2S_TDM_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_STEREO, static_cast<i2s_tdm_slot_mask_t>(I2S_TDM_SLOT0 | I2S_TDM_SLOT1));
  tdm.slot_cfg = tdmSlot;
  tdm.slot_cfg.total_slot = 2; // TX-only stereo ES8311; ES7210 4-slot TDM is not enabled
  tdm.gpio_cfg.mclk = static_cast<gpio_num_t>(cfg::kAudioMclkPin);
  tdm.gpio_cfg.bclk = static_cast<gpio_num_t>(cfg::kAudioBclkPin);
  tdm.gpio_cfg.ws = static_cast<gpio_num_t>(cfg::kAudioWsPin);
  tdm.gpio_cfg.dout = static_cast<gpio_num_t>(cfg::kAudioDoutPin);
  tdm.gpio_cfg.din = I2S_GPIO_UNUSED; // ES7210/mic data is intentionally not routed into this TX-only output path
  err = i2s_channel_init_tdm_mode(tx, &tdm);
  if(err != ESP_OK) { Serial.printf("[audio] i2s tdm init err=%d\n", static_cast<int>(err)); i2s_del_channel(tx); return false; }
  // The data wrapper enables TX on the first esp_codec_dev_open(); starting it
  // disabled lets each short tone reconfigure while stopped without extra errors.
  tx_ = tx;

  audio_codec_i2s_cfg_t i2sCfg{}; i2sCfg.port = 0; i2sCfg.tx_handle = tx; i2sCfg.rx_handle = nullptr;
  const audio_codec_data_if_t* dataIf = audio_codec_new_i2s_data(&i2sCfg);
  if(!dataIf) { Serial.println("[audio] data_if failed"); return false; }
  dataIf_ = const_cast<audio_codec_data_if_t*>(dataIf);
  audio_codec_i2c_cfg_t i2cCfg{}; i2cCfg.port = 0; i2cCfg.addr = cfg::kAudioEs8311Address; i2cCfg.bus_handle = i2cBus;
  const audio_codec_ctrl_if_t* ctrlIf = audio_codec_new_i2c_ctrl(&i2cCfg);
  if(!ctrlIf) { Serial.println("[audio] i2c ctrl failed"); return false; }
  ctrlIf_ = const_cast<audio_codec_ctrl_if_t*>(ctrlIf);
  const audio_codec_gpio_if_t* gpioIf = audio_codec_new_gpio();
  if(!gpioIf) { Serial.println("[audio] gpio_if failed"); return false; }
  gpioIf_ = const_cast<audio_codec_gpio_if_t*>(gpioIf);

  es8311_codec_cfg_t codecCfg{};
  codecCfg.codec_mode = ESP_CODEC_DEV_WORK_MODE_DAC;
  codecCfg.ctrl_if = ctrlIf;
  codecCfg.gpio_if = gpioIf;
  codecCfg.pa_pin = cfg::kAudioPaPin;
  codecCfg.use_mclk = true;
  codecCfg.hw_gain.pa_gain = 6;
  const audio_codec_if_t* codecIf = es8311_codec_new(&codecCfg);
  if(!codecIf) { Serial.println("[audio] ES8311 init failed (I2C 0x18)"); paOff(); return false; }
  codecIf_ = const_cast<audio_codec_if_t*>(codecIf);
  esp_codec_dev_cfg_t devCfg{}; devCfg.dev_type = ESP_CODEC_DEV_TYPE_OUT; devCfg.codec_if = codecIf; devCfg.data_if = dataIf;
  esp_codec_dev_handle_t dev = esp_codec_dev_new(&devCfg);
  if(!dev) { Serial.println("[audio] playback device creation failed"); paOff(); return false; }
  playback_ = dev;
  paOff();

  queue_ = xQueueCreate(1, sizeof(uint8_t));
  if(!queue_) { Serial.println("[audio] queue allocation failed"); return false; }
  const BaseType_t taskOk = xTaskCreatePinnedToCore(taskEntry, "alertAudio", 3072, this, 1, &task_, 1);
  if(taskOk != pdPASS) { Serial.println("[audio] worker creation failed"); return false; }
  available_.store(true);
  Serial.println("[audio] ES8311 ready (output-only, PA off, 16kHz stereo 16-bit)");
  return true;
}

bool AlertAudio::play(Pattern pattern) {
  if(!available_.load() || !queue_ || !validPattern(pattern)) return false;
  stopRequested_.store(false);
  uint8_t p = static_cast<uint8_t>(pattern);
  return xQueueOverwrite(queue_, &p) == pdPASS;
}

void AlertAudio::stop() { stopRequested_.store(true); }
