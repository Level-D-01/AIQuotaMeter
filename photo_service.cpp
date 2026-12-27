#include "photo_service.h"
#include <dirent.h>
#include <sys/stat.h>
#include <cstring>
#include <cctype>
#include <strings.h>
#include <algorithm>
#include <esp_heap_caps.h>
#include <esp_random.h>
#include <esp_vfs_fat.h>
#include "config.h"

namespace {
constexpr uint32_t kBmpHeaderBytes = 62;
constexpr uint32_t kBmpImageBytes = 52u * 300u;
constexpr uint32_t kUploadSessionTimeoutMs = 30000;
constexpr uint32_t kDownloadSessionTimeoutMs = 30000;
constexpr uint32_t kMaxTransferBytes = 128u * 1024u * 1024u;
constexpr size_t kTransferChunk = PhotoService::kChunkBytes;
constexpr size_t kListPage = 64;
constexpr char kTmpPrefix[] = ".aqm-tmp-";

uint16_t rd16(const uint8_t* p) { return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8); }
uint32_t rd32(const uint8_t* p) { return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) | (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24); }
int32_t rd32s(const uint8_t* p) { return static_cast<int32_t>(rd32(p)); }

uint32_t crc32Update(uint32_t crc, const uint8_t* data, size_t len) {
  static uint32_t table[256]; static bool ready = false;
  if(!ready) { for(uint32_t i = 0; i < 256; ++i) { uint32_t c = i; for(int k = 0; k < 8; ++k) c = (c & 1u) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1); table[i] = c; } ready = true; }
  for(size_t i = 0; i < len; ++i) crc = table[(crc ^ data[i]) & 0xffu] ^ (crc >> 8);
  return crc;
}
uint32_t crc32Final(uint32_t running) { return ~running; }

int b64Value(char c) { if(c >= 'A' && c <= 'Z') return c - 'A'; if(c >= 'a' && c <= 'z') return c - 'a' + 26; if(c >= '0' && c <= '9') return c - '0' + 52; if(c == '+') return 62; if(c == '/') return 63; return -1; }
size_t b64Encode(const uint8_t* in, size_t n, char* out) {
  static const char T[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  size_t o = 0; size_t i = 0;
  while(i + 3 <= n) { const uint32_t v = (static_cast<uint32_t>(in[i]) << 16) | (static_cast<uint32_t>(in[i + 1]) << 8) | in[i + 2]; out[o++] = T[(v >> 18) & 63]; out[o++] = T[(v >> 12) & 63]; out[o++] = T[(v >> 6) & 63]; out[o++] = T[v & 63]; i += 3; }
  if(i < n) { uint32_t v = static_cast<uint32_t>(in[i]) << 16; if(i + 1 < n) v |= static_cast<uint32_t>(in[i + 1]) << 8; out[o++] = T[(v >> 18) & 63]; out[o++] = T[(v >> 12) & 63]; out[o++] = (i + 1 < n) ? T[(v >> 6) & 63] : '='; out[o++] = '='; }
  out[o] = '\0'; return o;
}
int b64Decode(const char* in, uint8_t* out, size_t cap) {
  if(!in) return -1; const size_t n = strlen(in); if(n == 0 || (n & 3u)) return -1;
  size_t o = 0;
  for(size_t i = 0; i < n; i += 4) {
    const char a = in[i], b = in[i + 1], c = in[i + 2], d = in[i + 3];
    const int va = b64Value(a), vb = b64Value(b); if(va < 0 || vb < 0) return -1;
    const bool p1 = (c == '='), p2 = (d == '=');
    const int vc = p1 ? 0 : b64Value(c), vd = p2 ? 0 : b64Value(d); if(vc < 0 || vd < 0) return -1;
    if(p1 && !p2) return -1; if((p1 || p2) && i + 4 != n) return -1;
    const uint32_t v = (static_cast<uint32_t>(va) << 18) | (static_cast<uint32_t>(vb) << 12) | (static_cast<uint32_t>(vc) << 6) | static_cast<uint32_t>(vd);
    const int bytes = p2 ? (p1 ? 1 : 2) : 3;
    if(o + static_cast<size_t>(bytes) > cap) return -1;
    out[o++] = static_cast<uint8_t>((v >> 16) & 0xff); if(bytes >= 2) out[o++] = static_cast<uint8_t>((v >> 8) & 0xff); if(bytes == 3) out[o++] = static_cast<uint8_t>(v & 0xff);
  }
  return static_cast<int>(o);
}

bool hasBmpExt(const char* name) { const size_t n = strlen(name); return n > 4 && strcasecmp(name + n - 4, ".bmp") == 0; }
bool underFrames(const char* path) { const char* base = PhotoService::kFramesDir; const size_t n = strlen(base); return strncmp(path, base, n) == 0 && (path[n] == '\0' || path[n] == '/'); }
bool underPath(const char* path, const char* prefix) { const size_t n = strlen(prefix); return strncmp(path, prefix, n) == 0 && (path[n] == '\0' || path[n] == '/'); }

bool normalizeSdPath(const char* in, char* out, size_t cap, bool allowRoot) {
  if(!in || !out || cap < 8) return false;
  if(strncmp(in, "/sdcard", 7) != 0) return false;
  const char* p = in + 7;
  if(*p == '\0') { if(!allowRoot || strlen(in) >= cap) return false; strcpy(out, in); return true; }
  if(*p != '/') return false;
  const char* q = p + 1; if(*q == '\0') return false;
  while(*q) {
    const char* e = q;
    while(*e && *e != '/') { const unsigned char c = static_cast<unsigned char>(*e); if(c < 0x20 || c == 0x7f || c == '\\') return false; ++e; }
    const size_t n = static_cast<size_t>(e - q); if(n == 0) return false;
    if((n == 1 && q[0] == '.') || (n == 2 && q[0] == '.' && q[1] == '.')) return false;
    if(*e == '/' && e[1] == '\0') return false;
    q = *e ? e + 1 : e;
  }
  if(strlen(in) >= cap) return false; strcpy(out, in); return true;
}
bool parentDir(const char* path, char* out, size_t cap) {
  const char* slash = strrchr(path, '/'); if(!slash || slash == path) return false;
  const size_t n = static_cast<size_t>(slash - path); if(n == 0 || n >= cap) return false; memcpy(out, path, n); out[n] = '\0'; return true;
}

} // namespace

bool PhotoService::begin(HistoryLog* log, Ui* ui) {
  log_ = log; ui_ = ui;
  frame_ = static_cast<uint8_t*>(heap_caps_malloc(kFrameWidth * kFrameHeight / 8, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if(!frame_) frame_ = static_cast<uint8_t*>(malloc(kFrameWidth * kFrameHeight / 8));
  return frame_ != nullptr;
}

void PhotoService::setInterval(uint32_t seconds) {
  intervalSeconds_ = seconds;
  if(active_) nextDueMs_ = millis() + seconds * 1000UL;
}

bool PhotoService::ensureFramesDirLocked() {
  struct stat st{};
  if(stat(kFramesDir, &st) == 0) return S_ISDIR(st.st_mode);
  mkdir("/sdcard/ai-dash", 0775);
  return mkdir(kFramesDir, 0775) == 0;
}

bool PhotoService::findAdjacent(const char* current, bool forward, char* out, size_t cap, bool& anyBmp, bool& sdOk) {
  anyBmp = false; sdOk = false; out[0] = '\0';
  if(!log_ || !log_->sdLock()) return false;
  bool opened = false;
  if(ensureFramesDirLocked()) {
    DIR* d = opendir(kFramesDir);
    if(d) {
      opened = true;
      char smallest[128] = "", largest[128] = "", best[128] = "";
      struct dirent* e;
      while((e = readdir(d)) != nullptr) {
        const char* n = e->d_name; if(n[0] == '.' && (n[1] == '\0' || (n[1] == '.' && n[2] == '\0'))) continue;
        if(strncmp(n, kTmpPrefix, strlen(kTmpPrefix)) == 0) continue;
        if(!hasBmpExt(n)) continue;
        if(strlen(n) >= 128) continue;
        anyBmp = true;
        if(!smallest[0] || strcmp(n, smallest) < 0) strncpy(smallest, n, sizeof(smallest) - 1);
        if(!largest[0] || strcmp(n, largest) > 0) strncpy(largest, n, sizeof(largest) - 1);
        if(current && current[0]) {
          if(forward && strcmp(n, current) > 0 && (!best[0] || strcmp(n, best) < 0)) strncpy(best, n, sizeof(best) - 1);
          if(!forward && strcmp(n, current) < 0 && (!best[0] || strcmp(n, best) > 0)) strncpy(best, n, sizeof(best) - 1);
        }
      }
      closedir(d);
      const char* pick = best[0] ? best : (smallest[0] ? (forward ? smallest : largest) : "");
      if(pick[0] && strlen(pick) < cap) strcpy(out, pick);
    }
  }
  log_->sdUnlock(); sdOk = opened && out[0] != '\0';
  if(opened && !out[0]) sdOk = true; // mounted directory scanned, just empty/invalid entries
  return out[0] != '\0';
}

bool PhotoService::validateBmpLocked(const char* path, uint8_t* destination) {
  struct stat st{};
  if(stat(path, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size != static_cast<long>(kBmpBytes)) return false;
  FILE* f = fopen(path, "rb"); if(!f) return false;
  uint8_t hdr[kBmpHeaderBytes]; bool ok = fread(hdr, 1, sizeof(hdr), f) == sizeof(hdr);
  if(ok) {
    ok = hdr[0] == 'B' && hdr[1] == 'M' && rd32(hdr + 2) == kBmpBytes && rd32(hdr + 10) == kBmpHeaderBytes && rd32(hdr + 14) == 40 &&
         rd32s(hdr + 18) == 400 && rd32s(hdr + 22) == 300 && rd16(hdr + 26) == 1 && rd16(hdr + 28) == 1 && rd32(hdr + 30) == 0 && rd32(hdr + 34) == kBmpImageBytes;
    // Palette entry 0 = black, entry 1 = white (BGR + reserved).
    ok = ok && hdr[54] == 0 && hdr[55] == 0 && hdr[56] == 0 && hdr[57] == 0 && hdr[58] == 255 && hdr[59] == 255 && hdr[60] == 255 && hdr[61] == 0;
  }
  uint8_t row[kBmpRowStride];
  for(int y = 0; ok && y < 300; ++y) {
    if(fread(row, 1, sizeof(row), f) != sizeof(row)) { ok = false; break; }
    if(destination) memcpy(destination + (299 - y) * kFrameStride, row, kFrameStride);
  }
  fclose(f); return ok;
}

void PhotoService::updateAlbumPosition() {
  albumIndex_ = 0; albumTotal_ = 0;
  if(!log_ || !current_[0] || !log_->sdLock()) return;
  uint32_t index = 0, total = 0;
  DIR* d = opendir(kFramesDir);
  if(d) {
    struct dirent* e;
    while((e = readdir(d)) != nullptr) {
      const char* n = e->d_name;
      if(n[0] == '.' && (n[1] == '\0' || (n[1] == '.' && n[2] == '\0'))) continue;
      if(strncmp(n, kTmpPrefix, strlen(kTmpPrefix)) == 0) continue;
      if(!hasBmpExt(n) || strlen(n) >= 128) continue;
      ++total;
      if(strcmp(n, current_) <= 0) ++index;
    }
    closedir(d);
  }
  log_->sdUnlock();
  if(index > total) index = total;
  albumIndex_ = static_cast<uint16_t>(index > 0xffffu ? 0xffffu : index);
  albumTotal_ = static_cast<uint16_t>(total > 0xffffu ? 0xffffu : total);
}

PhotoService::LoadResult PhotoService::loadFrame(const char* name) {
  if(!name || !name[0] || strchr(name, '/') || strlen(name) >= 128) return LoadResult::Invalid;
  char path[256]; snprintf(path, sizeof(path), "%s/%s", kFramesDir, name);
  if(!log_ || !log_->sdLock()) return LoadResult::NoSd;
  const bool ok = validateBmpLocked(path, frame_);
  log_->sdUnlock();
  return ok ? LoadResult::Ok : LoadResult::Invalid;
}

void PhotoService::enter(uint32_t nowMs) {
  if(!ui_ || !log_) return;
  active_ = true; paused_ = false; reloadCurrent_ = false; hasImage_ = false;
  if(!log_->sdMounted()) { ui_->showPhotoStatus(PhotoStatus::NoCard); return; }
  if(current_[0]) {
    const LoadResult lr = loadFrame(current_);
    if(lr == LoadResult::Ok) { hasImage_ = true; updateAlbumPosition(); nextDueMs_ = nowMs + intervalSeconds_ * 1000UL; ui_->showPhotoImage(frame_, paused_, albumIndex_, albumTotal_); return; }
    if(lr == LoadResult::NoSd) { ui_->showPhotoStatus(PhotoStatus::NoCard); return; }
  }
  advance(nowMs, true, true);
}

void PhotoService::advance(uint32_t nowMs, bool forward, bool /*fromEnter*/) {
  if(!ui_ || !log_) return;
  char cursor[128] = ""; strncpy(cursor, current_, sizeof(cursor) - 1);
  bool anyBmp = false;
  for(int tries = 0; tries < 320; ++tries) {
    char cand[128]; bool any = false, sdOk = false;
    if(!findAdjacent(cursor, forward, cand, sizeof(cand), any, sdOk)) {
      hasImage_ = false;
      if(!sdOk) ui_->showPhotoStatus(PhotoStatus::NoCard);
      else if(any) ui_->showPhotoStatus(PhotoStatus::Invalid);
      else ui_->showPhotoStatus(PhotoStatus::Empty);
      return;
    }
    anyBmp = any;
    const LoadResult lr = loadFrame(cand);
    if(lr == LoadResult::Ok) {
      strncpy(current_, cand, sizeof(current_) - 1); current_[sizeof(current_) - 1] = '\0';
      hasImage_ = true; updateAlbumPosition(); nextDueMs_ = nowMs + intervalSeconds_ * 1000UL; ui_->showPhotoImage(frame_, paused_, albumIndex_, albumTotal_); return;
    }
    if(lr == LoadResult::NoSd) { hasImage_ = false; ui_->showPhotoStatus(PhotoStatus::NoCard); return; }
    strncpy(cursor, cand, sizeof(cursor) - 1); cursor[sizeof(cursor) - 1] = '\0';
  }
  hasImage_ = false; ui_->showPhotoStatus(anyBmp ? PhotoStatus::Invalid : PhotoStatus::Empty);
}

void PhotoService::previous(uint32_t nowMs) { if(active_ && ui_ && ui_->isPhotoPage()) advance(nowMs, false); }
void PhotoService::next(uint32_t nowMs) { if(active_ && ui_ && ui_->isPhotoPage()) advance(nowMs, true); }
void PhotoService::togglePause(uint32_t nowMs) {
  if(!active_ || !hasImage_) return;
  paused_ = !paused_;
  if(!paused_) nextDueMs_ = nowMs + intervalSeconds_ * 1000UL;
  ui_->showPhotoImage(frame_, paused_, albumIndex_, albumTotal_);
}
void PhotoService::markAlbumChanged() { if(active_) reloadCurrent_ = true; }

void PhotoService::service(uint32_t nowMs) {
  if(log_) {
    if(!log_->sdMounted()) framesDirEnsured_ = false;
    else if(!framesDirEnsured_ && log_->sdLock()) { framesDirEnsured_ = ensureFramesDirLocked(); log_->sdUnlock(); }
  }
  if(upload_.active && static_cast<uint32_t>(nowMs - upload_.touchedMs) > kUploadSessionTimeoutMs) abortUpload();
  if(download_.active && static_cast<uint32_t>(nowMs - download_.touchedMs) > kDownloadSessionTimeoutMs) abortDownload();
  if(!active_ || !ui_ || !log_) return;
  if(!ui_->isPhotoPage()) { active_ = false; hasImage_ = false; return; }
  if(reloadCurrent_) {
    reloadCurrent_ = false;
    if(current_[0]) {
      const LoadResult lr = loadFrame(current_);
      if(lr == LoadResult::Ok) { hasImage_ = true; updateAlbumPosition(); nextDueMs_ = nowMs + intervalSeconds_ * 1000UL; ui_->showPhotoImage(frame_, paused_, albumIndex_, albumTotal_); return; }
      if(lr == LoadResult::NoSd) { hasImage_ = false; ui_->showPhotoStatus(PhotoStatus::NoCard); return; }
      current_[0] = '\0';
    }
    advance(nowMs, true); return;
  }
  if(hasImage_ && !paused_ && intervalSeconds_ > 0 && static_cast<int32_t>(nowMs - nextDueMs_) >= 0) advance(nowMs, true);
}

void PhotoService::abortUpload() {
  if(!upload_.active) return;
  char tmp[232]; strncpy(tmp, upload_.tmpPath, sizeof(tmp) - 1); tmp[sizeof(tmp) - 1] = '\0';
  const bool active = upload_.active; upload_ = UploadSession{};
  if(active && log_ && tmp[0] && log_->sdLock()) { remove(tmp); log_->sdUnlock(); }
  Serial.printf("[photo] upload session aborted; temp removed=%d\n", static_cast<int>(active));
}
void PhotoService::abortDownload() { download_ = DownloadSession{}; }
void PhotoService::abortSessionsUnder(const char* path) {
  if(upload_.active && (underPath(upload_.path, path) || underPath(path, upload_.path))) abortUpload();
  if(download_.active && (underPath(download_.path, path) || underPath(path, download_.path))) abortDownload();
}

namespace {
bool recursiveRemove(const char* path, int depth) {
  if(depth > 24) return false;
  struct stat st{};
  if(stat(path, &st) != 0) return false;
  if(S_ISDIR(st.st_mode)) {
    DIR* d = opendir(path);
    if(!d) return false;
    bool ok = true;
    struct dirent* e;
    while(ok && (e = readdir(d)) != nullptr) {
      const char* n = e->d_name;
      if(n[0] == '.' && (n[1] == '\0' || (n[1] == '.' && n[2] == '\0'))) continue;
      char child[300];
      if(snprintf(child, sizeof(child), "%s/%s", path, n) >= static_cast<int>(sizeof(child))) { ok = false; break; }
      if(!recursiveRemove(child, depth + 1)) ok = false;
    }
    closedir(d);
    if(!ok) return false;
    return rmdir(path) == 0;
  }
  return remove(path) == 0;
}
uint32_t freshSid() { uint32_t s = esp_random(); if(s == 0) s = 1; return s; }
} // namespace

bool PhotoService::handleFsOperation(const char* op, cJSON* req, cJSON* resp, const char** error) {
  if(error) *error = nullptr;
  auto fail = [&](const char* code) -> bool { if(error) *error = code; return false; };
  if(!log_) return fail("sd_unavailable");
  auto item = [&](const char* name) -> cJSON* { return cJSON_GetObjectItemCaseSensitive(req, name); };
  auto getPath = [&](const char* name, char* out, size_t cap, bool allowRoot) -> bool {
    cJSON* v = item(name); if(!cJSON_IsString(v) || !v->valuestring) return false;
    return normalizeSdPath(v->valuestring, out, cap, allowRoot);
  };
  auto getInt = [&](const char* name, int defaultValue, int& out) -> bool {
    cJSON* v = item(name); if(!v) { out = defaultValue; return true; }
    if(!cJSON_IsNumber(v) || v->valuedouble < -2147483648.0 || v->valuedouble > 2147483647.0) return false;
    const double d = v->valuedouble; const int i = static_cast<int>(d); if(d != static_cast<double>(i)) return false; out = i; return true;
  };
  auto getUInt64 = [&](const char* name, bool required, uint64_t& out) -> bool {
    cJSON* v = item(name);
    if(!v) return !required;
    if(!cJSON_IsNumber(v) || v->valuedouble < 0 || v->valuedouble > 9007199254740991.0) return false;
    const double d = v->valuedouble; if(d != static_cast<double>(static_cast<uint64_t>(d))) return false; out = static_cast<uint64_t>(d); return true;
  };

  if(strcmp(op, "fs.list") == 0) {
    char path[208]; if(!getPath("path", path, sizeof(path), true)) return fail("bad_path");
    int offset = 0; if(!getInt("offset", 0, offset) || offset < 0) return fail("bad_offset");
    if(!log_->sdLock()) return fail("not_mounted");
    struct stat st{};
    if(stat(path, &st) != 0) { log_->sdUnlock(); return fail("not_found"); }
    if(!S_ISDIR(st.st_mode)) { log_->sdUnlock(); return fail("not_dir"); }
    DIR* d = opendir(path);
    if(!d) { log_->sdUnlock(); return fail("open_failed"); }
    cJSON* arr = cJSON_CreateArray();
    int seen = 0, count = 0; bool more = false;
    struct dirent* e;
    while((e = readdir(d)) != nullptr) {
      const char* n = e->d_name;
      if(n[0] == '.' && (n[1] == '\0' || (n[1] == '.' && n[2] == '\0'))) continue;
      if(strncmp(n, ".aqm-tmp-", 9) == 0) continue;
      if(seen++ < offset) continue;
      if(count >= static_cast<int>(kListPage)) { more = true; break; }
      char child[260];
      if(snprintf(child, sizeof(child), "%s/%s", path, n) >= static_cast<int>(sizeof(child))) continue;
      struct stat cs{};
      if(stat(child, &cs) != 0) continue;
      cJSON* o = cJSON_CreateObject();
      cJSON_AddStringToObject(o, "name", n); cJSON_AddStringToObject(o, "path", child);
      cJSON_AddBoolToObject(o, "dir", S_ISDIR(cs.st_mode));
      cJSON_AddNumberToObject(o, "size", static_cast<double>(cs.st_size));
      cJSON_AddNumberToObject(o, "mtime", static_cast<double>(cs.st_mtime));
      cJSON_AddItemToArray(arr, o); ++count;
    }
    closedir(d); log_->sdUnlock();
    cJSON_AddStringToObject(resp, "path", path);
    cJSON_AddItemToObject(resp, "entries", arr);
    cJSON_AddNumberToObject(resp, "count", count);
    cJSON_AddNumberToObject(resp, "nextOffset", more ? offset + count : -1);
    return true;
  }

  if(strcmp(op, "fs.free") == 0) {
    if(!log_->sdLock()) return fail("not_mounted");
    uint64_t total = 0, freeBytes = 0; const esp_err_t e = esp_vfs_fat_info("/sdcard", &total, &freeBytes);
    log_->sdUnlock();
    if(e != ESP_OK) return fail("free_failed");
    cJSON_AddNumberToObject(resp, "total", static_cast<double>(total));
    cJSON_AddNumberToObject(resp, "free", static_cast<double>(freeBytes));
    return true;
  }

  if(strcmp(op, "fs.mkdir") == 0) {
    char path[208]; if(!getPath("path", path, sizeof(path), false)) return fail("bad_path");
    if(!log_->sdLock()) return fail("not_mounted");
    struct stat st{};
    if(stat(path, &st) == 0) { log_->sdUnlock(); return fail("exists"); }
    const bool ok = mkdir(path, 0775) == 0; log_->sdUnlock();
    if(!ok) return fail("mkdir_failed");
    if(underFrames(path)) markAlbumChanged();
    log_->logAdmin("fs_mkdir", true);
    cJSON_AddStringToObject(resp, "path", path); return true;
  }

  if(strcmp(op, "fs.remove") == 0) {
    char path[208]; if(!getPath("path", path, sizeof(path), false)) return fail("bad_path");
    abortSessionsUnder(path);
    if(!log_->sdLock()) return fail("not_mounted");
    struct stat st{}; if(stat(path, &st) != 0) { log_->sdUnlock(); return fail("not_found"); }
    const bool ok = recursiveRemove(path, 0); log_->sdUnlock();
    if(!ok) return fail("remove_failed");
    if(underFrames(path)) markAlbumChanged();
    log_->logAdmin("fs_remove", true);
    cJSON_AddStringToObject(resp, "path", path); return true;
  }

  if(strcmp(op, "fs.rename") == 0) {
    char from[208], to[208]; if(!getPath("from", from, sizeof(from), false) || !getPath("to", to, sizeof(to), false)) return fail("bad_path");
    if(strcmp(from, to) == 0) { cJSON_AddStringToObject(resp, "from", from); cJSON_AddStringToObject(resp, "to", to); return true; }
    abortSessionsUnder(from); abortSessionsUnder(to);
    if(!log_->sdLock()) return fail("not_mounted");
    struct stat st{};
    if(stat(from, &st) != 0) { log_->sdUnlock(); return fail("not_found"); }
    if(stat(to, &st) == 0) { log_->sdUnlock(); return fail("exists"); }
    const bool ok = rename(from, to) == 0; log_->sdUnlock();
    if(!ok) return fail("rename_failed");
    if(underFrames(from) || underFrames(to)) markAlbumChanged();
    log_->logAdmin("fs_rename", true);
    cJSON_AddStringToObject(resp, "from", from); cJSON_AddStringToObject(resp, "to", to); return true;
  }

  if(strcmp(op, "fs.put.begin") == 0) {
    char path[208]; if(!getPath("path", path, sizeof(path), false)) return fail("bad_path");
    uint64_t size = 0, crc = 0;
    if(!getUInt64("size", true, size) || size > kMaxTransferBytes) return fail("bad_size");
    if(!getUInt64("crc", true, crc) || crc > 0xffffffffULL) return fail("bad_crc");
    cJSON* ov = item("overwrite"); const bool overwrite = ov ? cJSON_IsTrue(ov) : false;
    if(ov && !cJSON_IsBool(ov)) return fail("bad_overwrite");
    if(upload_.active) abortUpload();
    char parent[200];
    if(!parentDir(path, parent, sizeof(parent))) return fail("bad_path");
    const uint32_t sid = freshSid();
    char tmp[232]; if(snprintf(tmp, sizeof(tmp), "%s/.aqm-tmp-%lu", parent, static_cast<unsigned long>(sid)) >= static_cast<int>(sizeof(tmp))) return fail("path_too_long");
    if(!log_->sdLock()) return fail("not_mounted");
    struct stat st{};
    if(stat(parent, &st) != 0 || !S_ISDIR(st.st_mode)) { log_->sdUnlock(); return fail("no_dir"); }
    if(stat(path, &st) == 0) {
      if(S_ISDIR(st.st_mode)) { log_->sdUnlock(); return fail("is_dir"); }
      if(!overwrite) { log_->sdUnlock(); return fail("exists"); }
    }
    uint64_t total = 0, freeBytes = 0;
    if(esp_vfs_fat_info("/sdcard", &total, &freeBytes) == ESP_OK && total > 0 && size + 8192ULL > freeBytes) { log_->sdUnlock(); return fail("no_space"); }
    FILE* f = fopen(tmp, "wb");
    if(!f) { log_->sdUnlock(); return fail("io_error"); }
    fclose(f);
    log_->sdUnlock();
    upload_.active = true; upload_.sid = sid; upload_.expectedSize = static_cast<uint32_t>(size); upload_.received = 0;
    upload_.expectedCrc = static_cast<uint32_t>(crc); upload_.runningCrc = 0xFFFFFFFFu; upload_.nextSeq = 0; upload_.touchedMs = millis(); upload_.overwrite = overwrite;
    strncpy(upload_.path, path, sizeof(upload_.path) - 1); strncpy(upload_.tmpPath, tmp, sizeof(upload_.tmpPath) - 1);
    cJSON_AddNumberToObject(resp, "sid", static_cast<double>(sid));
    cJSON_AddNumberToObject(resp, "chunk", static_cast<double>(kTransferChunk));
    cJSON_AddStringToObject(resp, "path", path);
    return true;
  }

  if(strcmp(op, "fs.put.chunk") == 0) {
    uint64_t sid64 = 0; if(!getUInt64("sid", true, sid64) || sid64 == 0 || sid64 > 0xffffffffULL) return fail("no_session");
    int seq = -1; if(!getInt("seq", -1, seq) || seq < 0) return fail("bad_seq");
    cJSON* di = item("data"); if(!cJSON_IsString(di) || !di->valuestring) return fail("bad_data");
    if(!upload_.active || upload_.sid != static_cast<uint32_t>(sid64)) return fail("no_session");
    if(seq < static_cast<int>(upload_.nextSeq)) { cJSON_AddBoolToObject(resp, "duplicate", true); cJSON_AddNumberToObject(resp, "next", upload_.nextSeq); return true; }
    if(seq != static_cast<int>(upload_.nextSeq)) { cJSON_AddNumberToObject(resp, "next", upload_.nextSeq); return fail("seq_mismatch"); }
    uint8_t data[kTransferChunk];
    const int n = b64Decode(di->valuestring, data, sizeof(data)); if(n < 0) return fail("bad_data");
    if(upload_.received + static_cast<uint32_t>(n) > upload_.expectedSize) { abortUpload(); return fail("size_exceeded"); }
    if(!log_->sdLock()) return fail("not_mounted");
    FILE* f = fopen(upload_.tmpPath, "ab");
    bool ok = f != nullptr;
    if(ok) { ok = n == 0 || fwrite(data, 1, static_cast<size_t>(n), f) == static_cast<size_t>(n); if(ok) ok = fflush(f) == 0; fclose(f); }
    log_->sdUnlock();
    if(!ok) { memset(data, 0, sizeof(data)); abortUpload(); return fail("io_error"); }
    if(n > 0) upload_.runningCrc = crc32Update(upload_.runningCrc, data, static_cast<size_t>(n));
    memset(data, 0, sizeof(data));
    upload_.received += static_cast<uint32_t>(n); upload_.nextSeq++; upload_.touchedMs = millis();
    cJSON_AddNumberToObject(resp, "next", upload_.nextSeq); cJSON_AddNumberToObject(resp, "received", upload_.received);
    return true;
  }

  if(strcmp(op, "fs.put.end") == 0) {
    uint64_t sid64 = 0; if(!getUInt64("sid", true, sid64) || sid64 == 0 || sid64 > 0xffffffffULL) return fail("no_session");
    if(!upload_.active || upload_.sid != static_cast<uint32_t>(sid64)) return fail("no_session");
    if(upload_.received != upload_.expectedSize) { const uint32_t got = upload_.received, want = upload_.expectedSize, seen = upload_.nextSeq; cJSON_AddNumberToObject(resp, "received", got); cJSON_AddNumberToObject(resp, "expected", want); cJSON_AddNumberToObject(resp, "chunks", seen); Serial.printf("[fs] put.end size mismatch got=%lu want=%lu chunks=%lu\n", static_cast<unsigned long>(got), static_cast<unsigned long>(want), static_cast<unsigned long>(seen)); abortUpload(); return fail("size_mismatch"); }
    if(crc32Final(upload_.runningCrc) != upload_.expectedCrc) { abortUpload(); return fail("crc_mismatch"); }
    const char* finalPath = upload_.path; const uint32_t size = upload_.received; const uint32_t finalCrc = crc32Final(upload_.runningCrc);
    if(!log_->sdLock()) return fail("not_mounted");
    if(underFrames(finalPath) && hasBmpExt(finalPath) && !validateBmpLocked(upload_.tmpPath, nullptr)) { log_->sdUnlock(); abortUpload(); return fail("invalid_bmp"); }
    struct stat st{}; if(stat(finalPath, &st) == 0) {
      if(S_ISDIR(st.st_mode)) { log_->sdUnlock(); abortUpload(); return fail("is_dir"); }
      if(!upload_.overwrite) { log_->sdUnlock(); abortUpload(); return fail("exists"); }
      if(remove(finalPath) != 0) { log_->sdUnlock(); abortUpload(); return fail("io_error"); }
    }
    const bool ok = rename(upload_.tmpPath, finalPath) == 0;
    log_->sdUnlock();
    if(!ok) { abortUpload(); return fail("io_error"); }
    char donePath[208]; strncpy(donePath, upload_.path, sizeof(donePath) - 1); donePath[sizeof(donePath) - 1] = '\0';
    upload_ = UploadSession{};
    if(underFrames(donePath)) markAlbumChanged();
    log_->logAdmin("fs_upload", true);
    cJSON_AddStringToObject(resp, "path", donePath); cJSON_AddNumberToObject(resp, "size", static_cast<double>(size));
    cJSON_AddNumberToObject(resp, "crc", static_cast<double>(finalCrc));
    return true;
  }

  if(strcmp(op, "fs.put.abort") == 0) {
    cJSON* si = item("sid");
    if(si) { uint64_t sid64; if(!getUInt64("sid", true, sid64)) return fail("bad_sid"); if(upload_.active && upload_.sid == static_cast<uint32_t>(sid64)) abortUpload(); }
    else if(upload_.active) abortUpload();
    return true;
  }

  if(strcmp(op, "fs.get.begin") == 0) {
    char path[208]; if(!getPath("path", path, sizeof(path), false)) return fail("bad_path");
    if(!log_->sdLock()) return fail("not_mounted");
    struct stat st{}; if(stat(path, &st) != 0) { log_->sdUnlock(); return fail("not_found"); }
    if(!S_ISREG(st.st_mode)) { log_->sdUnlock(); return fail("not_file"); }
    if(st.st_size < 0 || static_cast<uint64_t>(st.st_size) > kMaxTransferBytes) { log_->sdUnlock(); return fail("too_large"); }
    FILE* f = fopen(path, "rb"); if(!f) { log_->sdUnlock(); return fail("open_failed"); }
    fclose(f); log_->sdUnlock();
    if(download_.active) abortDownload();
    download_.active = true; download_.sid = freshSid(); download_.size = static_cast<uint64_t>(st.st_size); download_.touchedMs = millis();
    strncpy(download_.path, path, sizeof(download_.path) - 1);
    cJSON_AddNumberToObject(resp, "sid", static_cast<double>(download_.sid));
    cJSON_AddNumberToObject(resp, "size", static_cast<double>(download_.size));
    cJSON_AddNumberToObject(resp, "chunk", static_cast<double>(kTransferChunk));
    cJSON_AddStringToObject(resp, "path", path);
    return true;
  }

  if(strcmp(op, "fs.get.chunk") == 0) {
    uint64_t sid64 = 0, offset = 0;
    if(!getUInt64("sid", true, sid64) || sid64 == 0 || sid64 > 0xffffffffULL) return fail("no_session");
    if(!getUInt64("offset", true, offset)) return fail("bad_offset");
    if(!download_.active || download_.sid != static_cast<uint32_t>(sid64)) return fail("no_session");
    if(offset > download_.size) return fail("bad_offset");
    const size_t want = static_cast<size_t>(std::min<uint64_t>(kTransferChunk, download_.size - offset));
    uint8_t data[kTransferChunk];
    if(!log_->sdLock()) return fail("not_mounted");
    FILE* f = fopen(download_.path, "rb"); bool ok = f != nullptr;
    if(ok) ok = fseek(f, static_cast<long>(offset), SEEK_SET) == 0;
    const size_t got = ok ? fread(data, 1, want, f) : 0;
    if(f) fclose(f);
    log_->sdUnlock();
    if(!ok || got != want) return fail("io_error");
    char encoded[kTransferChunk * 2]; b64Encode(data, got, encoded);
    const uint32_t c = got ? crc32Final(crc32Update(0xFFFFFFFFu, data, got)) : 0;
    download_.touchedMs = millis();
    cJSON_AddStringToObject(resp, "data", encoded);
    cJSON_AddNumberToObject(resp, "offset", static_cast<double>(offset));
    cJSON_AddNumberToObject(resp, "next", static_cast<double>(offset + got));
    cJSON_AddBoolToObject(resp, "eof", offset + got >= download_.size);
    cJSON_AddNumberToObject(resp, "crc", static_cast<double>(c));
    cJSON_AddNumberToObject(resp, "size", static_cast<double>(download_.size));
    return true;
  }

  if(strcmp(op, "fs.get.end") == 0) {
    uint64_t sid64 = 0; if(!getUInt64("sid", true, sid64) || sid64 == 0 || sid64 > 0xffffffffULL) return fail("no_session");
    if(download_.active && download_.sid == static_cast<uint32_t>(sid64)) abortDownload();
    return true;
  }

  return fail("unknown_fs_op");
}
