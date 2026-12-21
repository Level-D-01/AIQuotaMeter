#include "ota_update.h"
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <cJSON.h>
#include <esp_ota_ops.h>
#include <esp_partition.h>
#include <mbedtls/sha256.h>
#include <cctype>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include "config.h"

namespace {
constexpr size_t kMaxManifestBytes = 4096;
constexpr size_t kMaxImageUrl = 512;
constexpr uint32_t kIdleReadTimeoutMs = 20000;

bool failText(char* error, size_t cap, const char* fmt, ...) {
  if(error && cap) {
    va_list ap; va_start(ap, fmt); vsnprintf(error, cap, fmt, ap); va_end(ap);
  }
  return false;
}

void configureOtaTls(WiFiClientSecure& client) {
  client.useBuiltinCACertBundle();
  client.setTimeout(20000);
  client.setHandshakeTimeout(10);
}

bool isHex64(const char* s) {
  if(!s || strlen(s) != 64) return false;
  for(const char* p = s; *p; ++p) if(!isxdigit(static_cast<unsigned char>(*p))) return false;
  return true;
}

bool parseHttpsUrl(const char* url, size_t maxLen) {
  if(!url) return false;
  const size_t n = strlen(url);
  if(n < 9 || n >= maxLen || strncmp(url, "https://", 8) != 0) return false;
  for(size_t i = 0; i < n; ++i) { const unsigned char c = static_cast<unsigned char>(url[i]); if(c <= 0x20 || c >= 0x7f) return false; }
  return true;
}

bool parseSemver(const char* s, int v[3]) {
  if(!s) return false;
  const char* p = s;
  for(int i = 0; i < 3; ++i) {
    if(!isdigit(static_cast<unsigned char>(*p))) return false;
    int value = 0; int digits = 0;
    while(isdigit(static_cast<unsigned char>(*p))) { if(++digits > 6) return false; value = value * 10 + (*p - '0'); ++p; }
    v[i] = value;
    if(i < 2) { if(*p != '.') return false; ++p; }
  }
  return *p == '\0';
}

bool getManifest(const char* url, String& body, char* error, size_t errorCap) {
  WiFiClientSecure client;
  configureOtaTls(client);
  HTTPClient http;
  http.setConnectTimeout(7000); http.setTimeout(12000); http.setReuse(false);
  http.setFollowRedirects(HTTPC_DISABLE_FOLLOW_REDIRECTS);
  if(!http.begin(client, String(url))) return failText(error, errorCap, "manifest begin failed");
  http.addHeader("Accept", "application/json");
  http.setUserAgent(String("AIQuotaMeter/") + cfg::kFirmwareVersion + " OTA");
  const int code = http.GET();
  if(code != 200) { http.end(); return failText(error, errorCap, "manifest HTTP %d", code); }
  const int declared = http.getSize();
  if(declared > static_cast<int>(kMaxManifestBytes)) { http.end(); return failText(error, errorCap, "manifest too large (%d B)", declared); }
  if(declared == 0) { http.end(); return failText(error, errorCap, "empty manifest"); }
  body = http.getString();
  http.end();
  if(body.length() == 0 || body.length() > kMaxManifestBytes) return failText(error, errorCap, "bad manifest length %u", static_cast<unsigned>(body.length()));
  return true;
}
} // namespace

bool otaIsHttpsUrl(const char* url, size_t maxLen) { return parseHttpsUrl(url, maxLen); }

bool otaVersionIsNewer(const char* candidate, const char* current) {
  int a[3], b[3];
  if(!parseSemver(candidate, a) || !parseSemver(current, b)) return false;
  for(int i = 0; i < 3; ++i) if(a[i] != b[i]) return a[i] > b[i];
  return false;
}

bool otaUpdateFromManifest(const char* manifestUrl, OtaProgressCallback cb, void* ctx, char* error, size_t errorCap) {
  if(error && errorCap) error[0] = '\0';
  if(!parseHttpsUrl(manifestUrl, cfg::kOtaUrlMax)) return failText(error, errorCap, "manifest URL must be https:// and fit");
  String manifestBody;
  if(!getManifest(manifestUrl, manifestBody, error, errorCap)) return false;
  cJSON* root = cJSON_Parse(manifestBody.c_str());
  if(!root) return failText(error, errorCap, "manifest JSON invalid");
  const cJSON* ver = cJSON_GetObjectItemCaseSensitive(root, "version");
  const cJSON* url = cJSON_GetObjectItemCaseSensitive(root, "url");
  const cJSON* sha = cJSON_GetObjectItemCaseSensitive(root, "sha256");
  const cJSON* size = cJSON_GetObjectItemCaseSensitive(root, "size");
  if(!cJSON_IsString(ver) || !cJSON_IsString(url) || !cJSON_IsString(sha) || !cJSON_IsNumber(size)) {
    cJSON_Delete(root); return failText(error, errorCap, "manifest fields missing");
  }
  if(!otaVersionIsNewer(ver->valuestring, cfg::kFirmwareVersion)) {
    char bad[24]; strncpy(bad, ver->valuestring, sizeof(bad) - 1); bad[sizeof(bad) - 1] = '\0';
    cJSON_Delete(root); return failText(error, errorCap, "version %s not newer than %s", bad, cfg::kFirmwareVersion);
  }
  if(!parseHttpsUrl(url->valuestring, kMaxImageUrl) || !isHex64(sha->valuestring)) {
    cJSON_Delete(root); return failText(error, errorCap, "manifest URL or sha256 invalid");
  }
  const double sizeNum = size->valuedouble;
  if(!(sizeNum >= 16384.0) || sizeNum > 33554432.0 || sizeNum != static_cast<double>(static_cast<uint32_t>(sizeNum))) {
    cJSON_Delete(root); return failText(error, errorCap, "manifest size invalid");
  }
  const uint32_t imageSize = static_cast<uint32_t>(sizeNum);
  char expectedSha[65];
  for(int i = 0; i < 64; ++i) expectedSha[i] = static_cast<char>(tolower(static_cast<unsigned char>(sha->valuestring[i])));
  expectedSha[64] = '\0';
  String imageUrl(url->valuestring);
  char version[24]; strncpy(version, ver->valuestring, sizeof(version) - 1); version[sizeof(version) - 1] = '\0';
  cJSON_Delete(root);

  const esp_partition_t* part = esp_ota_get_next_update_partition(nullptr);
  if(!part) return failText(error, errorCap, "no inactive OTA partition");
  if(imageSize > part->size) return failText(error, errorCap, "image %u B exceeds slot %u B", static_cast<unsigned>(imageSize), static_cast<unsigned>(part->size));
  Serial.printf("[ota] manifest ok: target=%s version=%s size=%u sha256=%.12s... slot=%s\n", cfg::kFirmwareVersion, version, static_cast<unsigned>(imageSize), expectedSha, part->label);

  WiFiClientSecure client;
  configureOtaTls(client);
  HTTPClient http;
  http.setConnectTimeout(7000); http.setTimeout(15000); http.setReuse(false);
  http.setFollowRedirects(HTTPC_DISABLE_FOLLOW_REDIRECTS);
  if(!http.begin(client, imageUrl)) return failText(error, errorCap, "image begin failed");
  http.addHeader("Accept", "application/octet-stream");
  http.setUserAgent(String("AIQuotaMeter/") + cfg::kFirmwareVersion + " OTA");
  int code = http.GET();
  if(code != 200) { http.end(); return failText(error, errorCap, "image HTTP %d", code); }
  const int declared = http.getSize();
  if(declared < 0 || static_cast<uint32_t>(declared) != imageSize) { http.end(); return failText(error, errorCap, "image length %d != manifest %u", declared, static_cast<unsigned>(imageSize)); }

  esp_ota_handle_t handle = 0;
  mbedtls_sha256_context shaCtx; bool shaActive = false;
  bool httpOpen = true;
  auto cleanup = [&]() {
    if(handle) { esp_ota_abort(handle); handle = 0; }
    if(shaActive) { mbedtls_sha256_free(&shaCtx); shaActive = false; }
    if(httpOpen) { http.end(); httpOpen = false; }
  };
  auto abortOta = [&](const char* fmt, ...) -> bool {
    if(error && errorCap) { va_list ap; va_start(ap, fmt); vsnprintf(error, errorCap, fmt, ap); va_end(ap); }
    cleanup(); return false;
  };

  esp_err_t e = esp_ota_begin(part, static_cast<size_t>(imageSize), &handle);
  if(e != ESP_OK) return abortOta("esp_ota_begin: %s", esp_err_to_name(e));
  mbedtls_sha256_init(&shaCtx); shaActive = true;
  if(mbedtls_sha256_starts(&shaCtx, 0) != 0) return abortOta("sha256 start failed");
  if(cb) cb(ctx, OtaStage::Downloading, 0);
  Serial.printf("[ota] downloading %u B to %s\n", static_cast<unsigned>(imageSize), part->label);

  uint32_t offset = 0; uint8_t reported = 0;
  uint32_t lastDataMs = millis();
  uint8_t buf[2048];
  while(offset < imageSize) {
    const int avail = client.available();
    if(avail > 0) {
      size_t want = static_cast<size_t>(avail);
      if(want > sizeof(buf)) want = sizeof(buf);
      if(want > imageSize - offset) want = imageSize - offset;
      const int n = client.read(buf, want);
      if(n > 0) {
        if(mbedtls_sha256_update(&shaCtx, buf, static_cast<size_t>(n)) != 0) return abortOta("sha256 update failed");
        e = esp_ota_write(handle, buf, static_cast<size_t>(n));
        if(e != ESP_OK) return abortOta("esp_ota_write at %u: %s", static_cast<unsigned>(offset), esp_err_to_name(e));
        offset += static_cast<uint32_t>(n);
        lastDataMs = millis();
        const uint8_t pct = static_cast<uint8_t>((static_cast<uint64_t>(offset) * 100ULL) / imageSize);
        if(pct != reported) { reported = pct; if(cb) cb(ctx, OtaStage::Downloading, pct); }
      }
      continue;
    }
    if(!client.connected()) break;
    if(millis() - lastDataMs > kIdleReadTimeoutMs) return abortOta("download stalled at %u/%u B", static_cast<unsigned>(offset), static_cast<unsigned>(imageSize));
    delay(2);
  }
  if(offset != imageSize) return abortOta("short image %u/%u B", static_cast<unsigned>(offset), static_cast<unsigned>(imageSize));

  unsigned char digest[32];
  if(mbedtls_sha256_finish(&shaCtx, digest) != 0) return abortOta("sha256 finish failed");
  mbedtls_sha256_free(&shaCtx); shaActive = false;
  char actual[65];
  for(int i = 0; i < 32; ++i) snprintf(actual + i * 2, 3, "%02x", digest[i]);
  actual[64] = '\0';
  if(strcmp(actual, expectedSha) != 0) return abortOta("sha256 mismatch");
  if(cb) cb(ctx, OtaStage::Verifying, 100);
  Serial.println("[ota] sha256 verified; finalizing image");
  e = esp_ota_end(handle); handle = 0;
  if(e != ESP_OK) { http.end(); httpOpen = false; return failText(error, errorCap, "esp_ota_end: %s", esp_err_to_name(e)); }
  if(cb) cb(ctx, OtaStage::Rebooting, 100);
  e = esp_ota_set_boot_partition(part);
  if(e != ESP_OK) return abortOta("set boot: %s", esp_err_to_name(e));
  http.end(); httpOpen = false;
  Serial.printf("[ota] image verified; next boot=%s version=%s; restart pending\n", part->label, version);
  return true;
}
