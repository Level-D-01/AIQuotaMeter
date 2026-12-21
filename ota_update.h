#pragma once
#include <Arduino.h>
#include "app_state.h"

using OtaProgressCallback = void (*)(void* context, OtaStage stage, uint8_t percent);

// True for a bounded https:// URL only (no credentials or tokens are logged).
bool otaIsHttpsUrl(const char* url, size_t maxLen);
// Strict semver a.b.c; returns true when candidate > current.
bool otaVersionIsNewer(const char* candidate, const char* current);

// Downloads a JSON manifest and a firmware image over HTTPS, streams it into the
// ESP-IDF inactive OTA slot, checks declared length and SHA-256, then sets the
// next boot partition. It never formats flash and never touches the running slot.
// On any failure the previous boot selection is left unchanged.
bool otaUpdateFromManifest(const char* manifestUrl, OtaProgressCallback cb, void* ctx, char* error, size_t errorCap);
