#include "serial_console.h"
#include <cJSON.h>
#include "photo_service.h"
#include "ui_label_chars.h"
#include <cmath>

namespace {
int hexVal(char c) {
  if(c >= '0' && c <= '9') return c - '0';
  if(c >= 'a' && c <= 'f') return c - 'a' + 10;
  if(c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

// Bounded, paced writer for the explicit snapshot diagnostic. The global HWCDC TX
// timeout is zero, so the main loop never stalls when the host stops reading. This
// helper only runs while an operator explicitly requested a snapshot; it yields
// between slices and gives up after 1500 ms without progress.
bool writePaced(const uint8_t* data, size_t len) {
  size_t off = 0;
  uint32_t lastProgress = millis();
  while(off < len) {
    const size_t want = (len - off < 256) ? len - off : 256;
    const size_t n = Serial.write(data + off, want);
    if(n > 0) { off += n; lastProgress = millis(); }
    else {
      if(millis() - lastProgress > 1500) return false;
      delay(1);
    }
  }
  return true;
}

const char* providerSlug(uint8_t p) { return p == kProviderDeepSeek ? "deepseek" : (p == kProviderXixiapi ? "xixiapi" : ""); }
int providerFromSlug(const char* s) { if(!s) return -1; if(strcmp(s, "deepseek") == 0) return kProviderDeepSeek; if(strcmp(s, "xixiapi") == 0) return kProviderXixiapi; return -1; }
const char* protocolState(ProviderState s) {
  switch(s) {
    case ProviderState::Idle: return "idle";
    case ProviderState::Fetching: return "fetching";
    case ProviderState::Fresh: return "fresh";
    case ProviderState::Stale: return "cached";
    case ProviderState::AuthError: return "auth_error";
    case ProviderState::ProtocolError: return "protocol_error";
    case ProviderState::NetworkError: return "network_error";
    default: return "not_configured";
  }
}
void scrubJsonKey(cJSON* root) { cJSON* k = cJSON_GetObjectItemCaseSensitive(root, "key"); if(cJSON_IsString(k) && k->valuestring) memset(k->valuestring, 0, strlen(k->valuestring)); }
int jsonInt(const cJSON* item, int minV, int maxV) {
  if(!cJSON_IsNumber(item) || !std::isfinite(item->valuedouble)) return -1;
  const double d = item->valuedouble; if(d != static_cast<double>(static_cast<int>(d)) || d < minV || d > maxV) return -1; return static_cast<int>(d);
}

char* nextToken(char*& p) {
  while(*p == ' ' || *p == '\t') ++p;
  if(!*p) return nullptr;
  char* start = p;
  while(*p && *p != ' ' && *p != '\t') ++p;
  if(*p) *p++ = '\0';
  return start;
}
}

void SerialConsole::begin(ConfigStore* store, NetworkService* net, Board* board, Ui* ui, HistoryLog* log, PhotoService* photo, AlertAudio* audio, guardlogic::BalanceGuard* guard) {
  store_ = store; net_ = net; board_ = board; ui_ = ui; log_ = log; photo_ = photo; audio_ = audio; guard_ = guard; len_ = 0; overflow_ = false;
}

void SerialConsole::notifyConfigChanged() {
  if(ui_) ui_->notifyConfigReload();
}

bool SerialConsole::decode(const char* in, char* out, size_t cap) {
  if(!in || !out || cap == 0) return false;
  size_t n = 0;
  for(const char* p = in; *p; ++p) {
    char c = *p;
    if(c == '%') {
      int hi = hexVal(p[1]), lo = hexVal(p[2]);
      if(hi < 0 || lo < 0) return false;
      c = static_cast<char>((hi << 4) | lo);
      p += 2;
    }
    if(n + 1 >= cap) return false;
    out[n++] = c;
  }
  out[n] = '\0';
  return true;
}

void SerialConsole::printHelp() {
  Serial.println("");
  Serial.println("AIQuotaMeter USB console (UTF-8, arguments are percent-encoded)");
  Serial.println("  help                                      show this help");
  Serial.println("  status                                    show masked configuration/network state");
  Serial.println("  wifi <ssid> <password>                    save Wi-Fi and start connecting");
  Serial.println("  key deepseek <key>                        legacy: set first DeepSeek profile (use key manager for multiple)");
  Serial.println("  key xixiapi <key>                         legacy: set first xixiapi profile");
  Serial.println("  clear key deepseek|xixiapi                legacy: remove ALL profiles of that provider");
  Serial.println("  @@AQM <json>                              machine account protocol (tools/key_manager; never prints keys)");
  Serial.println("  audio test low|runway|auth|stale|stop     diagnostic short alert tone (output-only ES8311)");
  Serial.println("  audio status|vol <0..100>                 alert audio availability and diagnostic volume");
  Serial.println("  guard status|selftest|ack                  balance guard configuration / logic self-test / acknowledge");
  Serial.println("  guard qa trend <id>                       QA: feed synthetic 6h trend samples into RAM (not persisted)");
  Serial.println("  photo enter|exit|next|prev|pause|status   photo frame QA / status (images live in /sdcard/ai-dash/frames)");
  Serial.println("  clear wifi                                remove Wi-Fi credentials");
  Serial.println("  poll deepseek|xixiapi|all                 request an immediate refresh");
  Serial.println("  time <unix-utc-seconds>                   bring-up clock set; normal calibration is SNTP");
  Serial.println("  snapshot                                  dump current I1 framebuffer as hex (bring-up/QA)");
  Serial.println("  ota <https-manifest-url>                  validate/download OTA firmware to inactive slot and reboot");
  Serial.println("  ota status                                running OTA slot/state, next slot and current progress");
  Serial.println("  simkey key|keylong|boot|bootlong           inject a KEY/BOOT event in place of physical press (QA)");
  Serial.println("  log status|flush|clear                    TF history log status / flush / remove only ai-dash files");
  Serial.println("  log read cur|old [bytes]                  dump up to 2048 bytes from current or previous segment (QA)");
  Serial.println("  log qa <n>                                append n synthetic QA lines to exercise 10MiB rotation (QA)");
  Serial.println("Example: wifi MyHome%20WiFi p%40ssw0rd   (encode spaces, %, #, etc.; use %20 not +)");
  Serial.println("Keys are written to local NVS only and are never printed back.");
}

// Machine protocol for tools/key_manager: one JSON request per line, prefixed @@AQM.
// Responses never contain API keys. Debug logs remain plain lines and are ignored by the host.
void SerialConsole::handleProtocol(char* json) {
  cJSON* req = cJSON_Parse(json);
  cJSON* resp = cJSON_CreateObject();
  if(!resp) { if(req) cJSON_Delete(req); return; }
  const cJSON* rid = req && cJSON_IsObject(req) ? cJSON_GetObjectItemCaseSensitive(req, "rid") : nullptr;
  if(rid) { cJSON* copy = cJSON_Duplicate(rid, 1); if(copy) cJSON_AddItemToObject(resp, "rid", copy); } else cJSON_AddNullToObject(resp, "rid");
  auto finish = [&](bool ok, const char* error) {
    cJSON_AddBoolToObject(resp, "ok", ok);
    if(error) cJSON_AddStringToObject(resp, "error", error);
    char* text = cJSON_PrintUnformatted(resp);
    if(text) {
      String out = "@@AQM "; out += text; out += '\n';
      writePaced(reinterpret_cast<const uint8_t*>(out.c_str()), out.length());
      cJSON_free(text);
    }
    cJSON_Delete(resp); if(req) cJSON_Delete(req);
  };
  if(!req || !cJSON_IsObject(req)) { finish(false, "bad_json"); return; }
  const cJSON* opi = cJSON_GetObjectItemCaseSensitive(req, "op");
  if(!cJSON_IsString(opi) || !opi->valuestring[0]) { finish(false, "missing_op"); return; }
  char op[16]; snprintf(op, sizeof(op), "%s", opi->valuestring);
  cJSON_AddStringToObject(resp, "op", op);

  if(strcmp(op, "hello") == 0) {
    cJSON_AddNumberToObject(resp, "proto", 1);
    cJSON_AddStringToObject(resp, "fw", cfg::kFirmwareVersion);
    cJSON_AddNumberToObject(resp, "maxProfiles", kMaxAccountProfiles);
    cJSON_AddStringToObject(resp, "labelChars", kUiLabelChars);
    cJSON_AddBoolToObject(resp, "busy", net_ && net_->busy());
    cJSON* ps = cJSON_AddArrayToObject(resp, "providers");
    cJSON_AddItemToArray(ps, cJSON_CreateString("deepseek")); cJSON_AddItemToArray(ps, cJSON_CreateString("xixiapi"));
    finish(true, nullptr); return;
  }

  if(!store_) { finish(false, "no_store"); return; }
  if(strcmp(op, "list") == 0) {
    AccountInfo arr[kMaxAccountProfiles]; const size_t n = store_->listAccounts(arr, kMaxAccountProfiles);
    AppConfig cfg = store_->load();
    cJSON_AddNumberToObject(resp, "count", static_cast<double>(n));
    cJSON_AddNumberToObject(resp, "maxProfiles", kMaxAccountProfiles);
    cJSON_AddStringToObject(resp, "fw", cfg::kFirmwareVersion);
    cJSON_AddNumberToObject(resp, "configVersion", net_ ? net_->version() : 0);
    cJSON_AddBoolToObject(resp, "busy", net_ && net_->busy());
    cJSON* accounts = cJSON_AddArrayToObject(resp, "accounts");
    for(size_t i = 0; i < n; ++i) {
      const AccountInfo& info = arr[i];
      cJSON* a = cJSON_CreateObject();
      cJSON_AddNumberToObject(a, "id", info.id);
      cJSON_AddStringToObject(a, "provider", providerSlug(info.provider));
      cJSON_AddStringToObject(a, "label", info.label);
      cJSON_AddBoolToObject(a, "hasKey", true);
      cJSON* bound = cJSON_AddArrayToObject(a, "bound");
      for(int slot = 0; slot < 2; ++slot) if(cfg.slotProfileId[slot] == info.id) cJSON_AddItemToArray(bound, cJSON_CreateNumber(slot));
      AccountRuntime rt; BalanceModel cached;
      const bool hasRt = store_->getAccountRuntime(info.id, rt);
      const bool hasCache = store_->loadBalance(info.id, cached);
      cJSON_AddStringToObject(a, "state", hasRt ? protocolState(rt.state) : (hasCache ? "cached" : "idle"));
      cJSON_AddBoolToObject(a, "usable", hasCache ? cached.usable : (hasRt ? rt.usable : true));
      if(hasCache) {
        cJSON_AddStringToObject(a, "amount", cached.amount); cJSON_AddStringToObject(a, "currency", cached.currency);
        cJSON_AddNumberToObject(a, "fetchedAt", cached.fetchedAt); cJSON_AddStringToObject(a, "updated", cached.updated);
      }
      cJSON_AddItemToArray(accounts, a);
    }
    cJSON* slots = cJSON_AddArrayToObject(resp, "slots");
    for(int slot = 0; slot < 2; ++slot) {
      cJSON* s = cJSON_CreateObject(); cJSON_AddNumberToObject(s, "slot", slot);
      if(cfg.slotReady(slot)) {
        cJSON_AddNumberToObject(s, "profileId", cfg.slotProfileId[slot]); cJSON_AddStringToObject(s, "label", cfg.slotLabel[slot]); cJSON_AddStringToObject(s, "provider", providerSlug(cfg.slotProvider[slot])); cJSON_AddBoolToObject(s, "ready", true);
      } else { cJSON_AddNullToObject(s, "profileId"); cJSON_AddStringToObject(s, "label", ""); cJSON_AddStringToObject(s, "provider", ""); cJSON_AddBoolToObject(s, "ready", false); }
      cJSON_AddItemToArray(slots, s);
    }
    finish(true, nullptr); return;
  }

  if(strcmp(op, "add") == 0) {
    const cJSON* provi = cJSON_GetObjectItemCaseSensitive(req, "provider");
    const int prov = cJSON_IsString(provi) ? providerFromSlug(provi->valuestring) : -1;
    if(prov < 0) { finish(false, "bad_provider"); return; }
    const cJSON* li = cJSON_GetObjectItemCaseSensitive(req, "label"); if(li && !cJSON_IsString(li)) { finish(false, "bad_label"); return; }
    const cJSON* ki = cJSON_GetObjectItemCaseSensitive(req, "key"); if(!cJSON_IsString(ki) || !ki->valuestring) { finish(false, "missing_key"); return; }
    const size_t kn = strlen(ki->valuestring); if(kn == 0 || kn >= kApiKeyMax) { finish(false, "bad_key_length"); return; }
    char key[kApiKeyMax]; memcpy(key, ki->valuestring, kn + 1);
    uint16_t id = 0; const bool ok = store_->addAccount(static_cast<uint8_t>(prov), li ? li->valuestring : nullptr, key, id);
    memset(key, 0, sizeof(key)); scrubJsonKey(req);
    if(!ok) { finish(false, "add_failed"); return; }
    if(log_) log_->logAdmin("acct_added", true);
    cJSON_AddNumberToObject(resp, "id", id); finish(true, nullptr); return;
  }

  if(strcmp(op, "update") == 0) {
    const int id = jsonInt(cJSON_GetObjectItemCaseSensitive(req, "id"), 1, static_cast<int>(kMaxAccountProfiles)); if(id < 0) { finish(false, "bad_id"); return; }
    const cJSON* li = cJSON_GetObjectItemCaseSensitive(req, "label"); const cJSON* ki = cJSON_GetObjectItemCaseSensitive(req, "key");
    if(li && !cJSON_IsString(li)) { finish(false, "bad_label"); return; }
    const bool changeKey = ki != nullptr; if(changeKey && (!cJSON_IsString(ki) || !ki->valuestring)) { finish(false, "bad_key"); return; }
    if(!li && !changeKey) { finish(false, "nothing_to_update"); return; }
    char key[kApiKeyMax]; key[0] = '\0';
    if(changeKey) { const size_t kn = strlen(ki->valuestring); if(kn == 0 || kn >= sizeof(key)) { finish(false, "bad_key_length"); return; } memcpy(key, ki->valuestring, kn + 1); }
    const bool ok = store_->updateAccount(static_cast<uint16_t>(id), li ? li->valuestring : nullptr, key, changeKey);
    memset(key, 0, sizeof(key)); scrubJsonKey(req);
    if(!ok) { finish(false, "update_failed"); return; }
    if(changeKey && guard_) { const time_t nt = time(nullptr); const bool tv = nt >= static_cast<time_t>(1767225600LL); guard_->resetSession(static_cast<uint16_t>(id), tv ? static_cast<uint32_t>(nt) : 0); }
    if(log_) log_->logAdmin("acct_updated", true);
    notifyConfigChanged(); finish(true, nullptr); return;
  }

  if(strcmp(op, "delete") == 0) {
    const int id = jsonInt(cJSON_GetObjectItemCaseSensitive(req, "id"), 1, static_cast<int>(kMaxAccountProfiles)); if(id < 0) { finish(false, "bad_id"); return; }
    const bool ok = store_->deleteAccount(static_cast<uint16_t>(id)); if(!ok) { finish(false, "delete_failed"); return; }
    if(log_) log_->logAdmin("acct_deleted", true);
    notifyConfigChanged(); finish(true, nullptr); return;
  }

  if(strcmp(op, "bind") == 0) {
    const int slot = jsonInt(cJSON_GetObjectItemCaseSensitive(req, "slot"), 0, 1);
    const int id = jsonInt(cJSON_GetObjectItemCaseSensitive(req, "id"), 0, static_cast<int>(kMaxAccountProfiles));
    if(slot < 0 || id < 0) { finish(false, "bad_slot_or_id"); return; }
    if(!store_->bindAccount(static_cast<uint8_t>(slot), static_cast<uint16_t>(id))) { finish(false, "bind_failed"); return; }
    if(log_) log_->logAdmin("acct_bound", true);
    notifyConfigChanged(); finish(true, nullptr); return;
  }

  if(strcmp(op, "refresh") == 0) {
    const int slot = jsonInt(cJSON_GetObjectItemCaseSensitive(req, "slot"), 0, 1);
    if(slot < 0) { finish(false, "bad_slot"); return; }
    AppConfig cfg = store_->load(); if(!cfg.slotReady(slot)) { finish(false, "slot_unbound"); return; }
    if(net_) net_->requestRefresh(static_cast<uint8_t>(1u << slot));
    finish(true, nullptr); return;
  }

  if(strcmp(op, "wifi.status") == 0) {
    if(!net_) { finish(false, "net_unavailable"); return; }
    WifiRuntimeStatus ws; WifiScanEntry scans[16]; int n = 0; net_->getWifiStatus(ws, scans, 16, n);
    cJSON_AddBoolToObject(resp, "configured", ws.configured);
    cJSON_AddStringToObject(resp, "ssid", ws.ssid);
    cJSON_AddStringToObject(resp, "link", ws.link == 0 ? "off" : (ws.link == 1 ? "connecting" : "connected"));
    cJSON_AddStringToObject(resp, "lastResult", ws.lastResult == 0 ? "none" : (ws.lastResult == 1 ? "connecting" : (ws.lastResult == 2 ? "succeeded" : "failed")));
    cJSON_AddNumberToObject(resp, "rssi", ws.rssi); cJSON_AddStringToObject(resp, "ip", ws.ip);
    cJSON_AddBoolToObject(resp, "scanning", ws.scanning); cJSON_AddBoolToObject(resp, "scanOk", ws.scanOk); cJSON_AddNumberToObject(resp, "scanVersion", static_cast<double>(ws.scanVersion));
    cJSON_AddNumberToObject(resp, "scanCount", n);
    cJSON* arr = cJSON_AddArrayToObject(resp, "scanResults");
    for(int i = 0; i < n; ++i) { cJSON* it = cJSON_CreateObject(); cJSON_AddStringToObject(it, "ssid", scans[i].ssid); cJSON_AddNumberToObject(it, "rssi", scans[i].rssi); cJSON_AddNumberToObject(it, "channel", scans[i].channel); cJSON_AddBoolToObject(it, "secure", scans[i].secure); cJSON_AddItemToArray(arr, it); }
    finish(true, nullptr); return;
  }
  if(strcmp(op, "wifi.scan") == 0) {
    if(!net_) { finish(false, "net_unavailable"); return; }
    if(!net_->requestWifiScan()) { finish(false, "scan_busy"); return; }
    cJSON_AddNumberToObject(resp, "scanVersion", static_cast<double>(net_->scanVersion()));
    finish(true, nullptr); return;
  }
  if(strcmp(op, "wifi.set") == 0) {
    const cJSON* si = cJSON_GetObjectItemCaseSensitive(req, "ssid");
    const cJSON* pi = cJSON_GetObjectItemCaseSensitive(req, "password");
    if(!cJSON_IsString(si) || !si->valuestring || !cJSON_IsString(pi) || !pi->valuestring) { finish(false, "bad_wifi"); return; }
    const size_t sl = strlen(si->valuestring), pl = strlen(pi->valuestring);
    if(sl == 0 || sl >= 33) { finish(false, "bad_ssid"); return; }
    for(size_t i = 0; i < sl; ++i) { const unsigned char c = static_cast<unsigned char>(si->valuestring[i]); if(c < 0x20 || c == 0x7f) { finish(false, "bad_ssid"); return; } }
    if(pl >= 65 || (pl > 0 && pl < 8)) { finish(false, "bad_password"); return; }
    if(pl > 0) { for(size_t i = 0; i < pl; ++i) { const unsigned char c = static_cast<unsigned char>(pi->valuestring[i]); if(c < 0x20 || c > 0x7e) { finish(false, "bad_password"); return; } } }
    if(pl == 64) { for(size_t i = 0; i < 64; ++i) { const char c = pi->valuestring[i]; if(!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'))) { finish(false, "bad_password"); return; } } }
    char ssid[33]; char pass[65]; memcpy(ssid, si->valuestring, sl + 1); memcpy(pass, pi->valuestring, pl + 1);
    memset(pi->valuestring, 0, pl); // scrub the JSON copy before it is freed
    const bool saved = store_->saveWifi(ssid, pass);
    memset(pass, 0, sizeof(pass));
    if(!saved) { finish(false, "save_failed"); return; }
    if(net_) net_->markWifiCredentialsChanged();
    if(log_) log_->logAdmin("wifi_provisioned", true);
    notifyConfigChanged();
    cJSON_AddStringToObject(resp, "ssid", ssid); cJSON_AddBoolToObject(resp, "configured", true);
    finish(true, nullptr); return;
  }

  if(strncmp(op, "guard.", 6) == 0) {
    if(!guard_) { finish(false, "guard_unavailable"); return; }
    const time_t nowT = time(nullptr);
    const bool tv = nowT >= static_cast<time_t>(1767225600LL) && static_cast<uint64_t>(nowT) <= 0xffffffffULL;
    const uint32_t nowE = tv ? static_cast<uint32_t>(nowT) : 0;
    auto addSettingsObject = [&](cJSON* parent, const guardlogic::Settings& gs) {
      cJSON* s = cJSON_CreateObject();
      cJSON_AddBoolToObject(s, "autoSound", gs.autoSound); cJSON_AddNumberToObject(s, "volume", gs.volume);
      cJSON_AddBoolToObject(s, "quietEnabled", gs.quietEnabled); cJSON_AddNumberToObject(s, "quietStartMin", gs.quietStartMin);
      cJSON_AddNumberToObject(s, "quietEndMin", gs.quietEndMin); cJSON_AddNumberToObject(s, "repeatMinutes", gs.repeatMinutes);
      cJSON_AddItemToObject(parent, "settings", s);
    };
    if(strcmp(op, "guard.status") == 0) {
      const guardlogic::Settings& gs = guard_->settings();
      cJSON_AddBoolToObject(resp, "audioOk", audio_ && audio_->available());
      cJSON_AddBoolToObject(resp, "timeValid", tv); cJSON_AddNumberToObject(resp, "now", static_cast<double>(nowE));
      addSettingsObject(resp, gs);
      AppConfig cfg = store_->load();
      AccountInfo arr[kMaxAccountProfiles]; const size_t n = store_->listAccounts(arr, kMaxAccountProfiles);
      cJSON* ps = cJSON_CreateArray();
      for(size_t i = 0; i < n; ++i) {
        const AccountInfo& ai = arr[i];
        cJSON* pr = cJSON_CreateObject(); cJSON_AddNumberToObject(pr, "id", ai.id);
        cJSON_AddStringToObject(pr, "provider", providerSlug(ai.provider)); cJSON_AddStringToObject(pr, "label", ai.label);
        cJSON* bound = cJSON_AddArrayToObject(pr, "bound"); bool isBound = false;
        for(int slot = 0; slot < 2; ++slot) if(cfg.slotReady(slot) && cfg.slotProfileId[slot] == ai.id) { cJSON_AddItemToArray(bound, cJSON_CreateNumber(slot)); isBound = true; }
        cJSON_AddBoolToObject(pr, "boundNow", isBound);
        const guardlogic::Profile* gp = guard_->findProfile(ai.id);
        const guardlogic::Rule rule = gp ? gp->rule : guardlogic::Rule{};
        cJSON_AddBoolToObject(pr, "enabled", rule.enabled); cJSON_AddBoolToObject(pr, "lowEnabled", rule.lowEnabled);
        cJSON_AddNumberToObject(pr, "lowMicros", static_cast<double>(rule.lowMicros)); cJSON_AddStringToObject(pr, "currency", rule.currency);
        cJSON_AddNumberToObject(pr, "runwayDays", rule.runwayDays);
        const uint8_t active = gp ? static_cast<uint8_t>(gp->activeMask & 0x1f) : 0;
        cJSON* reasons = cJSON_AddArrayToObject(pr, "reasons");
        for(uint8_t r = 0; r < guardlogic::ReasonCount; ++r) if(active & guardlogic::bitFor(r)) cJSON_AddItemToArray(reasons, cJSON_CreateString(guardlogic::reasonName(r)));
        cJSON_AddBoolToObject(pr, "acked", active != 0 && gp && (gp->ackedMask & active) == active);
        cJSON_AddNumberToObject(pr, "lastAlertAt", gp ? static_cast<double>(gp->lastAlertEpoch) : 0.0);
        BalanceModel cached; const bool hasCache = store_->loadBalance(ai.id, cached);
        cJSON_AddBoolToObject(pr, "hasBalance", hasCache); cJSON_AddBoolToObject(pr, "numeric", hasCache && cached.numeric);
        if(hasCache) {
          if(cached.numeric) cJSON_AddNumberToObject(pr, "balanceMicros", static_cast<double>(cached.amountMicros));
          cJSON_AddStringToObject(pr, "balanceCurrency", cached.currency); cJSON_AddNumberToObject(pr, "fetchedAt", static_cast<double>(cached.fetchedAt));
        }
        const guardlogic::TrendResult tr = guard_->trend(ai.id, nowE, tv, cfg.pollSeconds);
        cJSON* trend = cJSON_CreateObject(); cJSON_AddBoolToObject(trend, "valid", tr.valid);
        const char* rc = "ok"; if(tr.reason == guardlogic::NeedMoreSamples) rc = "need_more_samples"; else if(tr.reason == guardlogic::NeedMoreTime) rc = "need_more_time"; else if(tr.reason == guardlogic::LowCoverage) rc = "low_coverage"; else if(tr.reason == guardlogic::TimeInvalid) rc = "time_invalid";
        cJSON_AddStringToObject(trend, "reasonCode", tr.valid ? "ok" : rc);
        cJSON_AddNumberToObject(trend, "dailyBurnMicros", tr.valid ? static_cast<double>(tr.dailyBurnMicros) : 0.0);
        cJSON_AddBoolToObject(trend, "infinite", tr.valid && tr.infinite);
        if(tr.valid && !tr.infinite) cJSON_AddNumberToObject(trend, "daysLeftMilli", static_cast<double>(tr.daysLeftMilli));
        cJSON_AddNumberToObject(trend, "coveredSeconds", tr.coveredSeconds); cJSON_AddNumberToObject(trend, "spanSeconds", tr.spanSeconds);
        cJSON_AddNumberToObject(trend, "sampleCount", tr.sampleCount);
        const guardlogic::TrendSeries* ts = guard_->findTrend(ai.id); if(ts && ts->currency[0]) cJSON_AddStringToObject(trend, "currency", ts->currency);
        cJSON_AddItemToObject(pr, "trend", trend);
        cJSON_AddItemToArray(ps, pr);
      }
      cJSON_AddItemToObject(resp, "profiles", ps);
      finish(true, nullptr); return;
    }
    if(strcmp(op, "guard.set") == 0) {
      const cJSON* a = cJSON_GetObjectItemCaseSensitive(req, "autoSound");
      const cJSON* v = cJSON_GetObjectItemCaseSensitive(req, "volume");
      const cJSON* q = cJSON_GetObjectItemCaseSensitive(req, "quietEnabled");
      const cJSON* qs = cJSON_GetObjectItemCaseSensitive(req, "quietStartMin");
      const cJSON* qe = cJSON_GetObjectItemCaseSensitive(req, "quietEndMin");
      const cJSON* rm = cJSON_GetObjectItemCaseSensitive(req, "repeatMinutes");
      if(!cJSON_IsBool(a) || !cJSON_IsBool(q) || !cJSON_IsNumber(v) || !cJSON_IsNumber(qs) || !cJSON_IsNumber(qe) || !cJSON_IsNumber(rm)) { finish(false, "invalid_arg"); return; }
      const double dv = v->valuedouble, dqs = qs->valuedouble, dqe = qe->valuedouble, dr = rm->valuedouble;
      if(dv < 0 || dv > 100 || dv != std::floor(dv) || dqs < 0 || dqs > 1439 || dqs != std::floor(dqs) || dqe < 0 || dqe > 1439 || dqe != std::floor(dqe) || dr < 0 || dr > 180 || dr != std::floor(dr)) { finish(false, "invalid_arg"); return; }
      guardlogic::Settings ns; ns.autoSound = cJSON_IsTrue(a); ns.volume = static_cast<uint8_t>(dv); ns.quietEnabled = cJSON_IsTrue(q);
      ns.quietStartMin = static_cast<uint16_t>(dqs); ns.quietEndMin = static_cast<uint16_t>(dqe); ns.repeatMinutes = static_cast<uint16_t>(dr);
      if(!guardlogic::validSettings(ns)) { finish(false, "invalid_arg"); return; }
      if(!store_->saveGuardSettings(ns)) { finish(false, "save_failed"); return; }
      guard_->setSettings(ns); if(audio_) audio_->setVolume(ns.volume);
      if(log_) log_->logAdmin("guard_set", true);
      addSettingsObject(resp, guard_->settings()); finish(true, nullptr); return;
    }
    if(strcmp(op, "guard.rule") == 0) {
      const cJSON* pi = cJSON_GetObjectItemCaseSensitive(req, "profile");
      if(!cJSON_IsNumber(pi) || pi->valuedouble != std::floor(pi->valuedouble) || pi->valuedouble < 1 || pi->valuedouble > kMaxAccountProfiles) { finish(false, "invalid_arg"); return; }
      const uint16_t id = static_cast<uint16_t>(pi->valuedouble); AccountInfo ai; if(!store_->getAccount(id, ai)) { finish(false, "profile_not_found"); return; }
      const cJSON* en = cJSON_GetObjectItemCaseSensitive(req, "enabled");
      const cJSON* le = cJSON_GetObjectItemCaseSensitive(req, "lowEnabled");
      const cJSON* lm = cJSON_GetObjectItemCaseSensitive(req, "lowMicros");
      const cJSON* cu = cJSON_GetObjectItemCaseSensitive(req, "currency");
      const cJSON* rd = cJSON_GetObjectItemCaseSensitive(req, "runwayDays");
      if(!cJSON_IsBool(en) || !cJSON_IsBool(le) || !cJSON_IsNumber(rd) || rd->valuedouble < 0 || rd->valuedouble > 99 || rd->valuedouble != std::floor(rd->valuedouble) || (cu && !cJSON_IsString(cu))) { finish(false, "invalid_arg"); return; }
      guardlogic::Rule rule; rule.enabled = cJSON_IsTrue(en); rule.lowEnabled = cJSON_IsTrue(le); rule.runwayDays = static_cast<uint8_t>(rd->valuedouble);
      if(cu && cJSON_IsString(cu)) { const size_t cn = strlen(cu->valuestring); if(cn >= sizeof(rule.currency)) { finish(false, "invalid_arg"); return; } memcpy(rule.currency, cu->valuestring, cn + 1); }
      if(rule.lowEnabled) {
        if(!cJSON_IsNumber(lm) || !std::isfinite(lm->valuedouble) || lm->valuedouble < 1 || lm->valuedouble > static_cast<double>(guardlogic::kMaxThresholdMicros) || lm->valuedouble != std::floor(lm->valuedouble)) { finish(false, "invalid_arg"); return; }
        if(!rule.currency[0]) { finish(false, "currency_unknown"); return; }
        rule.lowMicros = static_cast<int64_t>(lm->valuedouble);
        BalanceModel cached; if(!store_->loadBalance(id, cached) || !cached.numeric || !cached.currency[0]) { finish(false, "currency_unknown"); return; }
        if(strcmp(cached.currency, rule.currency) != 0) { finish(false, "currency_mismatch"); return; }
      } else { rule.lowMicros = 0; }
      if(!guardlogic::validRule(rule) || !guard_->setRule(id, rule)) { finish(false, "invalid_arg"); return; }
      const guardlogic::Profile* gp = guard_->findProfile(id); if(!gp || !store_->saveGuardProfile(*gp)) { finish(false, "save_failed"); return; }
      if(log_) log_->logAdmin("guard_rule", true);
      if(net_) { AppConfig cfg = store_->load(); uint8_t mask = 0; for(int slot = 0; slot < 2; ++slot) if(cfg.slotReady(slot) && cfg.slotProfileId[slot] == id) mask |= static_cast<uint8_t>(1u << slot); if(mask) net_->requestRefresh(mask); }
      cJSON_AddNumberToObject(resp, "profile", id); cJSON_AddBoolToObject(resp, "enabled", rule.enabled); cJSON_AddBoolToObject(resp, "lowEnabled", rule.lowEnabled);
      cJSON_AddNumberToObject(resp, "lowMicros", static_cast<double>(rule.lowMicros)); cJSON_AddStringToObject(resp, "currency", rule.currency); cJSON_AddNumberToObject(resp, "runwayDays", rule.runwayDays);
      finish(true, nullptr); return;
    }
    if(strcmp(op, "guard.ack") == 0) {
      const uint16_t bits = guard_->ackAll(tv, nowE); if(audio_) audio_->stop();
      cJSON_AddNumberToObject(resp, "acked", bits); finish(true, nullptr); return;
    }
    if(strcmp(op, "guard.test") == 0) {
      const cJSON* pati = cJSON_GetObjectItemCaseSensitive(req, "pattern");
      if(!cJSON_IsString(pati) || !pati->valuestring) { finish(false, "invalid_arg"); return; }
      int pat = -1;
      if(strcmp(pati->valuestring, "low") == 0) pat = AlertAudio::LowBalance;
      else if(strcmp(pati->valuestring, "runway") == 0) pat = AlertAudio::LowRunway;
      else if(strcmp(pati->valuestring, "auth") == 0) pat = AlertAudio::Auth;
      else if(strcmp(pati->valuestring, "stale") == 0) pat = AlertAudio::Stale;
      if(pat < 0) { finish(false, "invalid_arg"); return; }
      if(!audio_ || !audio_->available()) { finish(false, "audio_unavailable"); return; }
      audio_->setVolume(guard_->settings().volume);
      if(!audio_->play(static_cast<AlertAudio::Pattern>(pat))) { finish(false, "audio_unavailable"); return; }
      cJSON_AddStringToObject(resp, "pattern", pati->valuestring); cJSON_AddNumberToObject(resp, "volume", guard_->settings().volume);
      finish(true, nullptr); return;
    }
    finish(false, "unknown_op"); return;
  }

  if(strncmp(op, "fs.", 3) == 0) {
    if(!photo_) { finish(false, "photo_service_unavailable"); return; }
    const char* fsError = nullptr;
    const bool ok = photo_->handleFsOperation(op, req, resp, &fsError);
    finish(ok, ok ? nullptr : (fsError ? fsError : "fs_error"));
    return;
  }
  if(strcmp(op, "photo.status") == 0) {
    if(!photo_) { finish(false, "photo_service_unavailable"); return; }
    cJSON_AddNumberToObject(resp, "interval", static_cast<double>(photo_->interval()));
    cJSON_AddBoolToObject(resp, "active", photo_->isActive());
    cJSON_AddBoolToObject(resp, "paused", photo_->isPaused());
    cJSON_AddStringToObject(resp, "current", photo_->currentName());
    cJSON_AddStringToObject(resp, "framesDir", PhotoService::kFramesDir);
    cJSON_AddNumberToObject(resp, "width", PhotoService::kFrameWidth);
    cJSON_AddNumberToObject(resp, "height", PhotoService::kFrameHeight);
    cJSON_AddNumberToObject(resp, "uiMode", store_ ? store_->loadPhotoUiMode() : 0);
    finish(true, nullptr); return;
  }
  if(strcmp(op, "photo.config") == 0) {
    const cJSON* iv = cJSON_GetObjectItemCaseSensitive(req, "interval");
    const cJSON* um = cJSON_GetObjectItemCaseSensitive(req, "uiMode");
    const bool hasInterval = iv != nullptr;
    const bool hasMode = um != nullptr;
    if(!hasInterval && !hasMode) { finish(false, "bad_interval"); return; } // unchanged legacy missing-interval error
    uint32_t seconds = 0;
    if(hasInterval) {
      if(!cJSON_IsNumber(iv) || iv->valuedouble < 0 || iv->valuedouble > 86400 || iv->valuedouble != static_cast<double>(static_cast<int>(iv->valuedouble))) { finish(false, "bad_interval"); return; }
      seconds = static_cast<uint32_t>(iv->valuedouble);
    }
    uint8_t uiMode = 0;
    if(hasMode) {
      if(!cJSON_IsNumber(um) || (um->valuedouble != 0.0 && um->valuedouble != 1.0)) { finish(false, "bad_ui_mode"); return; }
      uiMode = static_cast<uint8_t>(um->valuedouble);
    }
    // Validate both fields before writing either preference.
    if(hasInterval && !store_->saveFrameInterval(seconds)) { finish(false, "save_failed"); return; }
    if(hasMode && !store_->savePhotoUiMode(uiMode)) { finish(false, "save_failed"); return; }
    if(hasInterval && photo_) photo_->setInterval(seconds);
    if(log_) log_->logAdmin("photo_config", true);
    notifyConfigChanged();
    const uint32_t currentInterval = photo_ ? photo_->interval() : (hasInterval ? seconds : 0);
    cJSON_AddNumberToObject(resp, "interval", static_cast<double>(hasInterval ? seconds : currentInterval));
    cJSON_AddNumberToObject(resp, "uiMode", static_cast<double>(hasMode ? uiMode : store_->loadPhotoUiMode()));
    finish(true, nullptr); return;
  }
  finish(false, "unknown_op");
}

void SerialConsole::dispatch(char* line) {
  if(strncmp(line, "@@AQM ", 6) == 0) { handleProtocol(line + 6); return; }
  char* p = line;
  char* cmd = nextToken(p);
  if(!cmd) return;
  if(strcmp(cmd, "help") == 0 || strcmp(cmd, "?") == 0) { printHelp(); return; }
  if(strcmp(cmd, "status") == 0) {
    AppConfig c = store_->load();
    const int tz = c.tzOffsetMinutes; const int tza = tz < 0 ? -tz : tz;
    AccountInfo accounts[kMaxAccountProfiles]; const size_t count = store_->listAccounts(accounts, kMaxAccountProfiles);
    Serial.printf("[cfg] wifi=%s deepseek=%s xixiapi=%s poll=%us\n", c.wifiReady() ? "SET" : "UNSET", store_->hasProvider(kProviderDeepSeek) ? "SET" : "UNSET", store_->hasProvider(kProviderXixiapi) ? "SET" : "UNSET", static_cast<unsigned>(c.pollSeconds));
    Serial.printf("[cfg] accounts=%u max=%u slot0=#%u slot1=#%u\n", static_cast<unsigned>(count), static_cast<unsigned>(kMaxAccountProfiles), static_cast<unsigned>(c.slotProfileId[0]), static_cast<unsigned>(c.slotProfileId[1]));
    Serial.printf("[cfg] prefs lang=%s anim=%s tz=UTC%s%02d:%02d\n", c.language == 1 ? "en" : "zh", c.animationsEnabled ? "on" : "off", tz < 0 ? "-" : "+", tza / 60, tza % 60);
    return;
  }
  if(strcmp(cmd, "wifi") == 0) {
    char* ssidEnc = nextToken(p); char* passEnc = nextToken(p);
    if(!ssidEnc || !passEnc) { Serial.println("[cfg] usage: wifi <encoded-ssid> <encoded-password>"); return; }
    char ssid[33]{}, pass[65]{};
    if(!decode(ssidEnc, ssid, sizeof(ssid)) || !decode(passEnc, pass, sizeof(pass)) || !ssid[0] || !pass[0]) { Serial.println("[cfg] invalid/oversize Wi-Fi argument"); return; }
    if(!store_->saveWifi(ssid, pass)) { Serial.println("[cfg] NVS save failed"); return; }
    Serial.println("[cfg] Wi-Fi saved; credentials are masked");
    memset(pass, 0, sizeof(pass));
    if(log_) log_->logAdmin("wifi_saved", true);
    if(net_) net_->markWifiCredentialsChanged();
    notifyConfigChanged();
    return;
  }
  if(strcmp(cmd, "key") == 0) {
    char* which = nextToken(p); char* valEnc = nextToken(p);
    if(!which || !valEnc) { Serial.println("[cfg] usage: key deepseek|xixiapi <encoded-key>"); return; }
    const bool ds = strcmp(which, "deepseek") == 0;
    const bool xx = strcmp(which, "xixiapi") == 0;
    if(!ds && !xx) { Serial.println("[cfg] unknown provider; use deepseek or xixiapi"); return; }
    char val[200]{};
    if(!decode(valEnc, val, sizeof(val)) || !val[0]) { Serial.println("[cfg] invalid/oversize key"); memset(val, 0, sizeof(val)); return; }
    const bool ok = store_->legacySetKey(ds ? kProviderDeepSeek : kProviderXixiapi, val);
    memset(val, 0, sizeof(val));
    if(ok && guard_) { AccountInfo tmp[kMaxAccountProfiles]; const size_t an = store_->listAccounts(tmp, kMaxAccountProfiles); const time_t nt = time(nullptr); const bool tv = nt >= static_cast<time_t>(1767225600LL); for(size_t ai = 0; ai < an; ++ai) if(tmp[ai].provider == (ds ? kProviderDeepSeek : kProviderXixiapi)) { guard_->resetSession(tmp[ai].id, tv ? static_cast<uint32_t>(nt) : 0); break; } }
    Serial.printf("[cfg] %s legacy profile key %s\n", which, ok ? "saved" : "failed to save");
    if(log_) log_->logAdmin(ds ? "deepseek_key_saved" : "xixiapi_key_saved", ok);
    if(ok) notifyConfigChanged();
    return;
  }
  if(strcmp(cmd, "clear") == 0) {
    char* what = nextToken(p);
    if(!what) { Serial.println("[cfg] usage: clear wifi | clear key deepseek|xixiapi"); return; }
    bool ok = false; const char* logAction = "unknown";
    if(strcmp(what, "wifi") == 0) {
      ok = store_->clearWifi(); logAction = "wifi_cleared";
    } else if(strcmp(what, "key") == 0) {
      char* which = nextToken(p); if(!which) { Serial.println("[cfg] usage: clear key deepseek|xixiapi"); return; }
      if(strcmp(which, "deepseek") == 0) { ok = store_->clearProviderAccounts(kProviderDeepSeek); logAction = "deepseek_key_cleared"; }
      else if(strcmp(which, "xixiapi") == 0) { ok = store_->clearProviderAccounts(kProviderXixiapi); logAction = "xixiapi_key_cleared"; }
      else { Serial.println("[cfg] unknown provider"); return; }
    } else { Serial.println("[cfg] unknown clear target"); return; }
    Serial.printf("[cfg] clear %s\n", ok ? "done" : "failed");
    if(log_) log_->logAdmin(logAction, ok);
    notifyConfigChanged();
    return;
  }
  if(strcmp(cmd, "time") == 0) {
    char* val = nextToken(p);
    if(!val) { Serial.println("[cfg] usage: time <unix-utc-seconds>"); return; }
    char* end = nullptr; const unsigned long long epoch = strtoull(val, &end, 10);
    if(!end || *end || epoch < 1767225600ULL || epoch > 4102444800ULL) { Serial.println("[cfg] invalid epoch"); return; }
    const bool ok = board_ && board_->writeRtcUtc(static_cast<time_t>(epoch));
    Serial.printf("[cfg] RTC clock set from USB=%d; periodic network sync remains required\n", static_cast<int>(ok));
    return;
  }
  if(strcmp(cmd, "snapshot") == 0) {
    if(!ui_) return;
    const char begin[] = "AQMFRAME1\r\n";
    if(!writePaced(reinterpret_cast<const uint8_t*>(begin), sizeof(begin) - 1)) return;
    const uint8_t* frame = ui_->frameData();
    constexpr size_t chunk = 64;
    char line[chunk * 2 + 1]; // 128 hex chars + '\n'
    for(size_t off = 0; off < cfg::kFrameBytes; off += chunk) {
      const size_t n = (cfg::kFrameBytes - off < chunk) ? cfg::kFrameBytes - off : chunk;
      for(size_t j = 0; j < n; ++j) snprintf(line + j * 2, 3, "%02X", frame[off + j]);
      line[n * 2] = '\n';
      if(!writePaced(reinterpret_cast<const uint8_t*>(line), n * 2 + 1)) return;
    }
    const char end[] = "AQMEND\r\n";
    writePaced(reinterpret_cast<const uint8_t*>(end), sizeof(end) - 1);
    return;
  }
  if(strcmp(cmd, "simkey") == 0) {
    char* which = nextToken(p); if(!ui_ || !which) { Serial.println("[ui] usage: simkey key|keylong|boot|bootlong"); return; }
    KeyEvent ev = KeyEvent::None;
    if(strcmp(which, "key") == 0) ev = KeyEvent::KeyShort;
    else if(strcmp(which, "keylong") == 0) ev = KeyEvent::KeyLong;
    else if(strcmp(which, "boot") == 0) ev = KeyEvent::BootShort;
    else if(strcmp(which, "bootlong") == 0) ev = KeyEvent::BootLong;
    else { Serial.println("[ui] usage: simkey key|keylong|boot|bootlong"); return; }
    // QA hook: exercise the same alert acknowledge path as a physical key, then Ui key path.
    if(guard_) { const time_t nt = time(nullptr); const bool tv = nt >= static_cast<time_t>(1767225600LL); if(guard_->ackAll(tv, tv ? static_cast<uint32_t>(nt) : 0) > 0 && audio_) audio_->stop(); }
    ui_->handleKey(ev);
    Serial.printf("[ui] injected %s\n", which);
    return;
  }
  if(strcmp(cmd, "ota") == 0) {
    char* arg = nextToken(p);
    if(!arg) { Serial.println("[ota] usage: ota <https-manifest-url> | ota status"); return; }
    if(strcmp(arg, "status") == 0) { net_->printOtaStatus(); return; }
    if(!net_->requestOta(arg)) { Serial.println("[ota] request rejected: need https:// URL fitting limit, or update already active"); return; }
    Serial.println("[ota] manifest request queued; do not power off during download");
    if(log_) log_->logAdmin("ota_requested", true);
    return;
  }
  if(strcmp(cmd, "log") == 0) {
    char* sub = nextToken(p);
    if(!sub || !log_) { Serial.println("[log] usage: log status|flush|clear|read cur|old [bytes]|qa <n>"); return; }
    if(strcmp(sub, "status") == 0) {
      const HistoryLog::Stats s = log_->stats();
      Serial.printf("[log] state=%s current=%lu old=%lu total=%lu rotations=%lu dropped=%lu queued=%lu qa=%lu\n", s.mounted ? "mounted" : "unmounted", static_cast<unsigned long>(s.currentBytes), static_cast<unsigned long>(s.oldBytes), static_cast<unsigned long>(s.currentBytes + s.oldBytes), static_cast<unsigned long>(s.rotations), static_cast<unsigned long>(s.dropped), static_cast<unsigned long>(s.queued), static_cast<unsigned long>(s.qaRemaining));
      return;
    }
    if(strcmp(sub, "flush") == 0) { log_->requestFlush(); Serial.println("[log] flush requested"); return; }
    if(strcmp(sub, "clear") == 0) { log_->requestClear(); Serial.println("[log] clear requested"); return; }
    if(strcmp(sub, "qa") == 0) {
      char* num = nextToken(p); if(!num) { Serial.println("[log] usage: log qa <lines>"); return; }
      char* end = nullptr; const unsigned long n = strtoul(num, &end, 10);
      if(!end || *end || n == 0 || n > 300000UL) { Serial.println("[log] invalid QA line count (1..300000)"); return; }
      log_->requestQa(static_cast<uint32_t>(n));
      Serial.printf("[log] QA queued lines=%lu\n", n); return;
    }
    if(strcmp(sub, "read") == 0) {
      char* seg = nextToken(p); char* num = nextToken(p);
      if(!seg) { Serial.println("[log] usage: log read cur|old [bytes]"); return; }
      const bool old = strcmp(seg, "old") == 0;
      if(!old && strcmp(seg, "cur") != 0) { Serial.println("[log] segment must be cur or old"); return; }
      size_t want = 512; if(num) { const unsigned long v = strtoul(num, nullptr, 10); want = v > 2048 ? 2048 : static_cast<size_t>(v); }
      size_t n = 0; const char* data = log_->readSegment(old, want, n);
      if(!data || n == 0) { Serial.printf("[log] no data in %s segment\n", old ? "old" : "cur"); return; }
      char hdr[64]; const int hn = snprintf(hdr, sizeof(hdr), "\n[log] BEGIN %s %u\n", old ? "old" : "cur", static_cast<unsigned>(n));
      writePaced(reinterpret_cast<const uint8_t*>(hdr), static_cast<size_t>(hn));
      writePaced(reinterpret_cast<const uint8_t*>(data), n);
      const char tail[] = "\n[log] END\n"; writePaced(reinterpret_cast<const uint8_t*>(tail), sizeof(tail) - 1);
      return;
    }
    Serial.println("[log] unknown subcommand"); return;
  }
  if(strcmp(cmd, "audio") == 0) {
    char* sub = nextToken(p);
    if(!audio_ || !sub) { Serial.println("[audio] usage: audio test low|runway|auth|stale|stop | audio status | audio vol <0..100>"); return; }
    if(strcmp(sub, "status") == 0) {
      Serial.printf("[audio] available=%d playing=%d volume=%u\n", audio_->available() ? 1 : 0, audio_->isPlaying() ? 1 : 0, static_cast<unsigned>(audio_->volume()));
    } else if(strcmp(sub, "vol") == 0) {
      char* num = nextToken(p); char* end = nullptr; const long v = num ? strtol(num, &end, 10) : -1;
      if(!num || !end || *end || v < 0 || v > 100) { Serial.println("[audio] usage: audio vol <0..100>"); return; }
      audio_->setVolume(static_cast<uint8_t>(v)); Serial.printf("[audio] volume=%u\n", static_cast<unsigned>(audio_->volume()));
    } else if(strcmp(sub, "stop") == 0) { audio_->stop(); Serial.println("[audio] stop requested");
    } else if(strcmp(sub, "test") == 0) {
      char* which = nextToken(p); int pat = -1;
      if(which && strcmp(which, "low") == 0) pat = AlertAudio::LowBalance;
      else if(which && strcmp(which, "runway") == 0) pat = AlertAudio::LowRunway;
      else if(which && strcmp(which, "auth") == 0) pat = AlertAudio::Auth;
      else if(which && strcmp(which, "stale") == 0) pat = AlertAudio::Stale;
      if(pat < 0) { Serial.println("[audio] test pattern low|runway|auth|stale"); return; }
      const bool ok = audio_->available() && audio_->play(static_cast<AlertAudio::Pattern>(pat));
      Serial.printf("[audio] test %s queued=%d\n", AlertAudio::patternName(static_cast<uint8_t>(pat)), ok ? 1 : 0);
      if(!ok) Serial.println("[audio] not available");
    } else { Serial.println("[audio] unknown subcommand"); }
    return;
  }

  if(strcmp(cmd, "guard") == 0) {
    char* sub = nextToken(p);
    if(!guard_ || !sub) { Serial.println("[guard] usage: guard status|selftest|ack"); return; }
    if(strcmp(sub, "selftest") == 0) {
      char err[40]{}; const bool ok = guardlogic::runSelfTests(err, sizeof(err));
      Serial.printf("[guard] selftest=%s%s%s\n", ok ? "PASS" : "FAIL", ok ? "" : " case=", ok ? "" : err); return;
    }
    if(strcmp(sub, "ack") == 0) { const time_t nt = time(nullptr); const bool tv = nt >= static_cast<time_t>(1767225600LL); const uint16_t bits = guard_->ackAll(tv, tv ? static_cast<uint32_t>(nt) : 0); if(audio_) audio_->stop(); Serial.printf("[guard] ack bits=%u\n", static_cast<unsigned>(bits)); return; }
    if(strcmp(sub, "qa") == 0) {
      char* kind = nextToken(p); char* ids = nextToken(p);
      if(!kind || strcmp(kind, "trend") != 0 || !ids || !board_) { Serial.println("[guard] usage: guard qa trend <profileId>  (QA: feed 6h synthetic 30m samples into RAM trend)"); return; }
      char* endp = nullptr; const long idl = strtol(ids, &endp, 10); const uint32_t nowT = static_cast<uint32_t>(time(nullptr));
      if(!endp || *endp || idl < 1 || idl > static_cast<long>(kMaxAccountProfiles) || nowT < 1767225600u) { Serial.println("[guard] qa invalid profile or RTC time"); return; }
      const uint16_t id = static_cast<uint16_t>(idl); const guardlogic::Profile* gp = guard_->findProfile(id);
      if(!gp || !gp->monitored) { Serial.println("[guard] qa requires a bound profile"); return; }
      BalanceModel cached; char cur[8] = ""; if(store_->loadBalance(id, cached) && cached.currency[0]) snprintf(cur, sizeof(cur), "%s", cached.currency); else if(gp->rule.currency[0]) snprintf(cur, sizeof(cur), "%s", gp->rule.currency);
      if(!cur[0]) { Serial.println("[guard] qa needs known currency"); return; }
      const AppConfig cfg = store_->load(); guard_->resetTrend(id);
      for(int i = 0; i < 13; ++i) { const uint32_t ep = nowT - static_cast<uint32_t>(12 - i) * 1800u; guard_->onFresh(id, ep, true, static_cast<int64_t>(100 - i) * 1000000LL, true, true, cur, cfg.pollSeconds); }
      const guardlogic::TrendResult tr = guard_->trend(id, nowT, true, cfg.pollSeconds);
      Serial.printf("[guard] qa trend profile=%u valid=%d burn_micros=%lld days_milli=%u samples=%u covered=%u\n", static_cast<unsigned>(id), tr.valid ? 1 : 0, static_cast<long long>(tr.dailyBurnMicros), static_cast<unsigned>(tr.daysLeftMilli), static_cast<unsigned>(tr.sampleCount), static_cast<unsigned>(tr.coveredSeconds)); return;
    }
    if(strcmp(sub, "status") == 0) {
      const guardlogic::Settings& gs = guard_->settings();
      Serial.printf("[guard] profiles=%u audio=%d autoSound=%d vol=%u quiet=%d %02u:%02u-%02u:%02u repeat=%u\n", static_cast<unsigned>(guard_->profileCount()), (audio_ && audio_->available()) ? 1 : 0, gs.autoSound ? 1 : 0, static_cast<unsigned>(gs.volume), gs.quietEnabled ? 1 : 0, gs.quietStartMin / 60, gs.quietStartMin % 60, gs.quietEndMin / 60, gs.quietEndMin % 60, static_cast<unsigned>(gs.repeatMinutes));
      for(size_t i = 0; i < guard_->profileCount(); ++i) { const guardlogic::Profile* gp = guard_->profileAt(i); Serial.printf("[guard] #%u %s active=0x%02x ack=0x%02x sent=0x%02x sound=%d runway=%u currency=%s\n", static_cast<unsigned>(gp->id), gp->rule.enabled ? (gp->monitored ? "on" : "unbound") : "off", static_cast<unsigned>(gp->activeMask), static_cast<unsigned>(gp->ackedMask), static_cast<unsigned>(gp->soundedMask), gp->rule.lowEnabled ? 1 : 0, static_cast<unsigned>(gp->rule.runwayDays), gp->rule.currency[0] ? gp->rule.currency : "-"); }
      return;
    }
    Serial.println("[guard] usage: guard status|selftest|ack"); return;
  }

  if(strcmp(cmd, "poll") == 0) {
    char* which = nextToken(p); uint8_t mask = 3;
    if(which) {
      if(strcmp(which, "left") == 0) mask = 1;
      else if(strcmp(which, "right") == 0) mask = 2;
      else if(strcmp(which, "deepseek") == 0 || strcmp(which, "xixiapi") == 0) {
        const AppConfig c = store_->load(); const uint8_t want = strcmp(which, "deepseek") == 0 ? kProviderDeepSeek : kProviderXixiapi; mask = 0;
        for(int slot = 0; slot < 2; ++slot) if(c.slotReady(slot) && c.slotProvider[slot] == want) mask |= static_cast<uint8_t>(1u << slot);
      } else if(strcmp(which, "all") != 0) { Serial.println("[net] usage: poll left|right|deepseek|xixiapi|all"); return; }
    }
    net_->requestRefresh(mask); Serial.println("[net] manual poll queued");
    return;
  }
  if(strcmp(cmd, "photo") == 0) {
    char* sub = nextToken(p);
    if(!photo_ || !ui_ || !sub) { Serial.println("[photo] usage: photo enter|exit|next|prev|pause|status"); return; }
    if(strcmp(sub, "enter") == 0) { ui_->showPhotoPage(); Serial.println("[photo] enter requested"); }
    else if(strcmp(sub, "exit") == 0) { ui_->leavePhoto(); Serial.println("[photo] exit requested"); }
    else if(strcmp(sub, "next") == 0) { photo_->next(millis()); Serial.println("[photo] next requested"); }
    else if(strcmp(sub, "prev") == 0) { photo_->previous(millis()); Serial.println("[photo] previous requested"); }
    else if(strcmp(sub, "pause") == 0) { photo_->togglePause(millis()); Serial.println("[photo] pause toggled"); }
    else if(strcmp(sub, "status") == 0) {
      Serial.printf("[photo] page=%d active=%d paused=%d interval=%us current=%s\n", static_cast<int>(ui_->isPhotoPage()), static_cast<int>(photo_->isActive()), static_cast<int>(photo_->isPaused()), static_cast<unsigned>(photo_->interval()), photo_->currentName()[0] ? photo_->currentName() : "(none)");
    } else Serial.println("[photo] usage: photo enter|exit|next|prev|pause|status");
    return;
  }
  Serial.println("[cfg] unknown command; type help");
}

void SerialConsole::poll() {
  // File-transfer JSON chunks are several hundred bytes. Drain the HWCDC RX FIFO in one
  // main-loop turn (small cap still avoids starving UI if a host floods the console).
  int budget = 4096;
  while(budget-- > 0 && Serial.available() > 0) {
    const int v = Serial.read(); if(v < 0) break;
    const char c = static_cast<char>(v);
    if(c == '\r' || c == '\n') {
      if(overflow_) { Serial.println("[cfg] line too long; ignored"); }
      else if(len_ > 0) { line_[len_] = '\0'; dispatch(line_); }
      memset(line_, 0, sizeof(line_));
      len_ = 0; overflow_ = false;
      // Do not echo command text: it may contain credentials.
    } else if(c == 0x08 || c == 0x7f) {
      if(len_ > 0) --len_;
    } else if(len_ + 1 < sizeof(line_)) {
      line_[len_++] = c;
    } else { overflow_ = true; }
  }
}
