# Third-party notices

## QuotaFrame — RLCD 4.2 target

- Project: QuotaFrame, https://github.com/eMUQI/QuotaFrame
- Local reference used for study: `QuotaFrame-main`, supplied in the Waveshare community examples folder.
- License: Mozilla Public License 2.0 (text in `THIRD_PARTY/MPL-2.0.txt`).
- Adapted into `display_st7305.cpp` (marked SPDX-License-Identifier: MPL-2.0): the ST7305 initialization/timing constants for the 400x300 landscape configuration, the measured TE/full-frame approach, and the 2x4 pixel-block packing layout.
- Modifications for this project: adapted to the Arduino-ESP32 3.3.12-cn toolchain and LVGL I1 buffers; renamed types; added DMA completion wait inside `show()`, frame counters, health logging, TE period measurement, and a different boolean canvas convention (LVGL 1=white).
- The rest of this project (UI, board services, NVS, networking, console) is separate code. This notice does not imply endorsement by QuotaFrame contributors.

## Waveshare ESP32-S3-RLCD-4.2 factory display driver

- Source: Waveshare factory program, `port_bsp/display_bsp.cpp`, reference commit `eb1f63427d735a22b9c30e22fa63ebddae1834d3` (credited via QuotaFrame's `UPSTREAM.md`).
- License: Apache License 2.0, Copyright 2026 Waveshare (text in `THIRD_PARTY/Apache-2.0.txt`).
- The ST7305 controller register initialization sequence and panel layout derive from this factory driver. QuotaFrame documents the provenance.

## Used libraries (not copied into this repository)

- LVGL 9.3.0 — MIT; installed at `Documents/Arduino/libraries/lvgl`; configuration `lv_conf.h` remains the shared user configuration.
- Espressif Arduino-ESP32 3.3.12-cn — LGPL-2.1 for core; its bundled libraries have their own licenses (WiFi/HTTPClient/NetworkClientSecure/Preferences/SPI).
- SensorLib 0.3.1 — MIT; used for the PCF85063 register transport. No vendor example's fixed clock value or audio code is included.
- U8g2 is installed on the machine but is not linked into this project.

## Certificate trust anchors

`trust_roots.h` contains public certificates captured from live certificate chains: DeepSeek's DigiCert Global Root G2, and xixiapi.io's WE1 intermediate plus GlobalSign ECC Root CA - R4 (intermediate added 2026-12-19 after the real board test). Certificates are public data. Verify and refresh them before a production release; do not replace certificate validation with an insecure connection.

## UI Chinese bitmap fonts

- `ui_font_12.c`, `ui_font_14.c`, `ui_font_16.c` are glyph bitmap data generated with `lv_font_conv 1.5.3` from the locally installed Windows font `Deng.ttf` (DengXian), for this personal DIY project. Only ASCII and the UI's actual 171 non-ASCII characters are embedded in 4bpp uncompressed LVGL fonts; the font file itself is not included. For public redistribution, review the font's license or regenerate the subset from an open-licensed CJK font (e.g. Noto Sans SC).

## ES8311 alert audio driver (vendored subset)

- Source: Espressif `esp_codec_dev` component, extracted from the board support package's `07_Audio_Test/src/ExternLib/esp_codec_dev` (Waveshare ESP32-S3-RLCD-4.2 examples, reference supplied with the board).
- License: Apache License 2.0, SPDX-FileCopyrightText: 2023 Espressif Systems (Shanghai) CO LTD. The original license text is kept at `src/esp_codec_dev/LICENSE` and source headers are unchanged.
- Included subset: `esp_codec_dev.c/.h`, `esp_codec_dev_if.c`, `esp_codec_dev_vol.c`, `audio_codec_sw_vol.c`, ES8311 driver and the I2C/I2S/GPIO platform adapters, headers needed to build them. The ES7210 microphone driver is not compiled or initialised.
- AIQuotaMeter modifications: (1) `es8311.c` configures the PA pin but keeps it disabled during codec open; PA is enabled only by `enable(true)` during a short alert tone and disabled on close; (2) `audio_codec_data_i2s.c` avoids disabling an already-disabled channel when the wrapper is closed between tones. No microphone recording/AFE code or vendor media is included.
