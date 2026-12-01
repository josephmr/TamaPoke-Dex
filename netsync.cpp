#include "netsync.h"
#include <Arduino.h>
#include <Preferences.h>
#include <string.h>
#include <stdio.h>
#include "pet.h"
#include "dex.h"

NetSync netSync;

const uint32_t NET_BACKOFF_MS[NET_BACKOFF_STEPS] = {
  15UL * 60 * 1000,      // one failure: the ordinary gap
  60UL * 60 * 1000,      // two in a row
  4UL * 60 * 60 * 1000,  // three or more: the Wi-Fi is gone, or the server refuses us
};

static Preferences gNetPrefs;

static const char *const STATUS_NAME[NET_STATUS_COUNT] = {
  "IDLE", "CONNECTING", "SENDING", "OK", "NO WIFI SET", "RADIO BUSY",
  "CANNOT JOIN WIFI", "NO SERVER", "REFUSED", "TOO SOON", "SERVER ERROR",
};
const char *netStatusName(uint8_t s) { return s < NET_STATUS_COUNT ? STATUS_NAME[s] : "?"; }

size_t netBase64(const uint8_t *in, size_t n, char *out, size_t cap) {
  static const char A[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  size_t need = (n + 2) / 3 * 4;
  if (need + 1 > cap) return 0;
  size_t o = 0;
  for (size_t i = 0; i < n; i += 3) {
    uint32_t v = (uint32_t)in[i] << 16;
    if (i + 1 < n) v |= (uint32_t)in[i + 1] << 8;
    if (i + 2 < n) v |= in[i + 2];
    out[o++] = A[(v >> 18) & 63];
    out[o++] = A[(v >> 12) & 63];
    out[o++] = i + 1 < n ? A[(v >> 6) & 63] : '=';
    out[o++] = i + 2 < n ? A[v & 63] : '=';
  }
  out[o] = 0;
  return o;
}

static void hexOf(const uint8_t *b, size_t n, char *out) {
  static const char H[] = "0123456789abcdef";
  for (size_t i = 0; i < n; i++) {
    out[2 * i] = H[b[i] >> 4];
    out[2 * i + 1] = H[b[i] & 15];
  }
  out[2 * n] = 0;
}

static bool allZero(const uint8_t *b, size_t n) {
  for (size_t i = 0; i < n; i++)
    if (b[i]) return false;
  return true;
}

void NetSync::begin(const char *fwVersion) {
  fw = fwVersion ? fwVersion : "";
  gNetPrefs.begin("tpnet", false);
  opened = true;
  gNetPrefs.getString("ssid", ssid, sizeof(ssid));
  gNetPrefs.getString("pass", pass, sizeof(pass));
  gNetPrefs.getString("code", code, sizeof(code));
  if (!gNetPrefs.getString("url", url, sizeof(url)) || !url[0])
    snprintf(url, sizeof(url), "%s", NET_DEFAULT_URL);
  syncedFp = gNetPrefs.getUInt("fp", 0);
  okEpoch = gNetPrefs.getUInt("okt", 0);
  // The secret is made ONCE, on the first boot that ever runs this, and then
  // never again: the server knows this board only by it. All zeroes means the
  // read failed or the RNG did; neither is a secret.
  if (gNetPrefs.getBytes("sec", secret, sizeof(secret)) != sizeof(secret) ||
      allZero(secret, sizeof(secret))) {
    for (int i = 0; i < 4 && allZero(secret, sizeof(secret)); i++)
      netFillRandom(secret, sizeof(secret));
    gNetPrefs.putBytes("sec", secret, sizeof(secret));
  }
  netDeviceId(id);
}

void NetSync::saveStr(const char *key, const char *v) {
  if (opened) gNetPrefs.putString(key, v);
}

bool NetSync::setSsid(const char *s) {
  if (!s || strlen(s) > NET_SSID_MAX) return false;
  snprintf(ssid, sizeof(ssid), "%s", s);
  saveStr("ssid", ssid);
  failStreak = 0;              // new settings deserve a prompt try
  return true;
}

bool NetSync::setPass(const char *s) {
  if (!s || strlen(s) > NET_PASS_MAX) return false;
  snprintf(pass, sizeof(pass), "%s", s);
  saveStr("pass", pass);
  failStreak = 0;
  return true;
}

bool NetSync::setUrl(const char *s) {
  if (!s || !*s) s = NET_DEFAULT_URL;
  size_t n = strlen(s);
  while (n && s[n - 1] == '/') n--;               // no trailing slash
  if (n > NET_URL_MAX || (strncmp(s, "https://", 8) && strncmp(s, "http://", 7))) return false;
  memcpy(url, s, n);
  url[n] = 0;
  saveStr("url", url);
  // A different server has never seen this board: its share code is not ours
  // there, and it holds none of our Pokedex yet.
  code[0] = 0;
  saveStr("code", code);
  syncedFp = 0;
  if (opened) gNetPrefs.putUInt("fp", 0);
  failStreak = 0;
  return true;
}

void NetSync::forget() {
  ssid[0] = pass[0] = code[0] = 0;
  snprintf(url, sizeof(url), "%s", NET_DEFAULT_URL);
  syncedFp = 0;
  okEpoch = 0;
  okMs = 0;
  failStreak = 0;
  if (!opened) return;
  // key by key rather than clear(): "sec" must survive
  gNetPrefs.putString("ssid", "");
  gNetPrefs.putString("pass", "");
  gNetPrefs.putString("code", "");
  gNetPrefs.putString("url", "");
  gNetPrefs.putUInt("fp", 0);
  gNetPrefs.putUInt("okt", 0);
}

uint32_t NetSync::fingerprint(const Pet &pet) {
  uint32_t h = 2166136261u;
  auto mix = [&h](const void *p, size_t n) {
    const uint8_t *b = (const uint8_t *)p;
    for (size_t i = 0; i < n; i++) h = (h ^ b[i]) * 16777619u;
  };
  mix(pet.dexReg, sizeof(pet.dexReg));
  mix(pet.dexShinyReg, sizeof(pet.dexShinyReg));
  for (uint8_t r = 0; r < GYM_REGIONS; r++) {
    uint16_t e = pet.badgeMask(r, false), x = pet.badgeMask(r, true);
    mix(&e, 2);
    mix(&x, 2);
  }
  mix(pet.trainerName, strnlen(pet.trainerName, sizeof(pet.trainerName)));
  int16_t sp = pet.speciesId;
  mix(&sp, 2);
  uint8_t sh = pet.shiny;
  mix(&sh, 1);
  return h ? h : 1;   // 0 is "never synced"
}

// Appends `s` as a JSON string. Only printable ASCII reaches the server: the
// keyboard cannot type anything else, and the server would strip it anyway.
static size_t jsonStr(char *out, size_t cap, size_t o, const char *s, size_t max) {
  if (o < cap) out[o] = '"';
  o++;
  for (size_t i = 0; i < max && s[i]; i++) {
    unsigned char c = (unsigned char)s[i];
    if (c < 0x20 || c > 0x7e) continue;
    if (c == '"' || c == '\\') {
      if (o < cap) out[o] = '\\';
      o++;
    }
    if (o < cap) out[o] = (char)c;
    o++;
  }
  if (o < cap) out[o] = '"';
  return o + 1;
}

size_t NetSync::buildBody(const Pet &pet, char *out, size_t cap) const {
  static char caught[(sizeof(Pet::dexReg) + 2) / 3 * 4 + 1];
  static char shinyB[(sizeof(Pet::dexShinyReg) + 2) / 3 * 4 + 1];
  netBase64(pet.dexReg, sizeof(pet.dexReg), caught, sizeof(caught));
  netBase64(pet.dexShinyReg, sizeof(pet.dexShinyReg), shinyB, sizeof(shinyB));
  size_t o = 0;
  auto put = [&](const char *fmt, auto... a) {
    int n = snprintf(o < cap ? out + o : nullptr, o < cap ? cap - o : 0, fmt, a...);
    if (n > 0) o += (size_t)n;
  };
  put("{\"v\":1,\"fw\":");
  o = jsonStr(out, cap, o, fw, 16);
  put(",\"dexCount\":%d,\"caught\":\"%s\",\"shiny\":\"%s\",\"trainer\":", DEX_COUNT, caught, shinyB);
  o = jsonStr(out, cap, o, pet.trainerName, sizeof(pet.trainerName));
  put(",\"avatar\":%u,\"medals\":%u,\"badges\":[", (unsigned)pet.avatar, (unsigned)pet.totalMedals);
  for (uint8_t r = 0; r < GYM_REGIONS; r++)
    put("%s{\"easy\":%u,\"hard\":%u}", r ? "," : "", (unsigned)pet.badgeMask(r, false),
        (unsigned)pet.badgeMask(r, true));
  put("],\"pet\":");
  if (pet.isEgg() || pet.speciesId < 1 || pet.speciesId > DEX_COUNT) {
    put("null");
  } else {
    put("{\"dex\":%d,\"level\":%u,\"shiny\":%s,\"nick\":", (int)pet.speciesId,
        (unsigned)pet.level(), pet.shiny ? "true" : "false");
    o = jsonStr(out, cap, o, pet.nick, sizeof(pet.nick));
    put("}");
  }
  put("}");
  if (o >= cap) {         // it did not fit: refuse rather than send half a body
    if (cap) out[0] = 0;
    return 0;
  }
  return o;
}

uint8_t NetSync::status() const {
  if (inFlight) return gNetTransport.progress ? gNetTransport.progress() : NET_CONNECTING;
  return last;
}

void NetSync::shareUrl(char *out, size_t cap) const {
  if (!cap) return;
  if (!code[0]) { out[0] = 0; return; }
  snprintf(out, cap, "%s/d/%s", url, code);
}

uint8_t NetSync::start(const Pet &pet, bool radioBusy, uint8_t kind, uint32_t nowMs) {
  if (inFlight) return status();
  if (!configured()) return last = NET_ERR_NOCFG;
  if (radioBusy) return last = NET_ERR_RADIO;
  static NetRequest req;          // ~1.3 KB: not on the loop task's stack
  memset(&req, 0, sizeof(req));
  snprintf(req.ssid, sizeof(req.ssid), "%s", ssid);
  snprintf(req.pass, sizeof(req.pass), "%s", pass);
  snprintf(req.url, sizeof(req.url), "%s%s", url, kind == REQ_RELINK ? "/api/v1/relink" : "/api/v1/sync");
  snprintf(req.id, sizeof(req.id), "%s", id);
  hexOf(secret, sizeof(secret), req.secret);
  if (kind == REQ_SYNC) {
    if (!buildBody(pet, req.body, sizeof(req.body))) return last = NET_ERR_SERVER;
  } else {
    snprintf(req.body, sizeof(req.body), "{}");
  }
  if (!gNetTransport.start || !gNetTransport.start(req)) return last = NET_ERR_RADIO;
  memset(req.pass, 0, sizeof(req.pass));   // the transport has its own copy
  memset(req.secret, 0, sizeof(req.secret));
  inFlight = true;
  attempted = true;
  lastAttemptMs = nowMs;
  reqKind = kind;
  pendingFp = fingerprint(pet);
  reqEpoch = pet.lastSeenEpoch;
  last = NET_CONNECTING;
  return NET_CONNECTING;
}

uint8_t NetSync::syncNow(const Pet &pet, bool radioBusy) {
  return start(pet, radioBusy, REQ_SYNC, millis());
}

uint8_t NetSync::relinkNow(const Pet &pet, bool radioBusy) {
  return start(pet, radioBusy, REQ_RELINK, millis());
}

// "shareCode":"K7QM-2XRA" -> K7QM-2XRA. The server's answer is small and flat,
// so a search for the key is enough; anything that does not look like a code
// is ignored rather than stored.
static bool parseCode(const char *resp, char *out, size_t cap) {
  const char *k = strstr(resp, "\"shareCode\"");
  if (!k) return false;
  k = strchr(k + 11, '"');
  if (!k) return false;
  k++;
  size_t n = 0;
  while (k[n] && k[n] != '"' && n < 11) {
    char c = k[n];
    if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-')) return false;
    n++;
  }
  if (k[n] != '"' || n < 8 || n + 1 > cap) return false;
  memcpy(out, k, n);
  out[n] = 0;
  return true;
}

void NetSync::finish(const NetResult &r, uint32_t nowMs) {
  inFlight = false;
  uint8_t s = r.status;
  if (s == NET_OK) {
    if (r.http == 200) s = NET_OK;
    else if (r.http == 401) s = NET_ERR_AUTH;
    else if (r.http == 429) s = NET_ERR_SLOW;
    else s = NET_ERR_SERVER;
  }
  if (s == NET_OK) {
    char c[12];
    if (parseCode(r.resp, c, sizeof(c)) && strcmp(c, code)) {
      snprintf(code, sizeof(code), "%s", c);
      saveStr("code", code);
    }
    if (reqKind == REQ_SYNC) {
      syncedFp = pendingFp;
      okEpoch = reqEpoch;
      if (opened) {
        gNetPrefs.putUInt("fp", syncedFp);
        gNetPrefs.putUInt("okt", okEpoch);
      }
    }
    okMs = nowMs ? nowMs : 1;
    failStreak = 0;
    char share[NET_URL_MAX + 16];
    shareUrl(share, sizeof(share));
    Serial.printf("net: %s OK share=%s\n", reqKind == REQ_RELINK ? "relink" : "sync", share);
  } else {
    if (failStreak < 255) failStreak++;
    Serial.printf("net: %s failed: %s (http %d)\n", reqKind == REQ_RELINK ? "relink" : "sync",
                  netStatusName(s), r.http);
  }
  last = s;
}

void NetSync::poll(uint32_t nowMs, const Pet &pet, bool idle, bool radioBusy) {
  if (inFlight) {
    static NetResult r;
    if (gNetTransport.poll && gNetTransport.poll(r)) {
      r.resp[sizeof(r.resp) - 1] = 0;
      finish(r, nowMs);
    }
    return;
  }
  if (!configured() || !idle || radioBusy) return;
  if (!dirty(pet)) return;
  if (attempted) {
    uint32_t gap = NET_AUTO_GAP_MS;
    if (failStreak) gap = NET_BACKOFF_MS[failStreak > NET_BACKOFF_STEPS ? NET_BACKOFF_STEPS - 1 : failStreak - 1];
    if (nowMs - lastAttemptMs < gap) return;
  }
  start(pet, radioBusy, REQ_SYNC, nowMs);
}

// ------------------------------------------------------------------ console --

static int nyb(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

// Hex -> text. The installer page sends credentials this way, so a password
// with leading or trailing spaces survives handleSerial()'s trim().
static bool unhex(const char *h, char *out, size_t cap) {
  size_t n = strlen(h);
  if (n & 1 || n / 2 + 1 > cap) return false;
  for (size_t i = 0; i < n; i += 2) {
    int a = nyb(h[i]), b = nyb(h[i + 1]);
    if (a < 0 || b < 0) return false;
    char c = (char)((a << 4) | b);
    if (!c) return false;
    out[i / 2] = c;
  }
  out[n / 2] = 0;
  return true;
}

// "CMD rest of line" -> "rest of line", or nullptr if `line` is not CMD.
static const char *argOf(const char *line, const char *cmd) {
  size_t n = strlen(cmd);
  if (strncmp(line, cmd, n)) return nullptr;
  if (line[n] == 0) return line + n;
  if (line[n] != ' ') return nullptr;
  return line + n + 1;
}

bool netSerialCommand(const char *line, const Pet &pet, bool radioBusy) {
  const char *a;
  static char tmp[NET_PASS_MAX + 2];
  if ((a = argOf(line, "WIFISSIDX"))) {
    bool ok = unhex(a, tmp, sizeof(tmp)) && netSync.setSsid(tmp);
    Serial.println(ok ? "net: wifi name set" : "ERR wifi name (hex, 1-32 bytes)");
  } else if ((a = argOf(line, "WIFISSID"))) {
    bool ok = *a && netSync.setSsid(a);
    Serial.println(ok ? "net: wifi name set" : "ERR wifi name (1-32 characters)");
  } else if ((a = argOf(line, "WIFIPASSX"))) {
    bool ok = (!*a || unhex(a, tmp, sizeof(tmp))) && netSync.setPass(*a ? tmp : "");
    Serial.println(ok ? "net: wifi password set" : "ERR wifi password (hex, up to 64 bytes)");
  } else if ((a = argOf(line, "WIFIPASS"))) {
    bool ok = netSync.setPass(a);   // empty = an open network
    Serial.println(ok ? "net: wifi password set" : "ERR wifi password (up to 64 characters)");
  } else if ((a = argOf(line, "SYNCURL"))) {
    bool ok = netSync.setUrl(a);
    Serial.printf(ok ? "net: server %s\n" : "ERR server url (http(s)://..., up to 96)\n", netSync.serverUrl());
  } else if (!strcmp(line, "SYNC")) {
    uint8_t s = netSync.syncNow(pet, radioBusy);
    Serial.printf("net: sync %s\n", s == NET_CONNECTING ? "started" : netStatusName(s));
  } else if (!strcmp(line, "NETNEWLINK")) {
    uint8_t s = netSync.relinkNow(pet, radioBusy);
    Serial.printf("net: relink %s\n", s == NET_CONNECTING ? "started" : netStatusName(s));
  } else if (!strcmp(line, "NETFORGET")) {
    netSync.forget();
    Serial.println("net: wifi, server and share code forgotten (the board's identity is kept)");
  } else if (!strcmp(line, "NETINFO")) {
    // NEVER the password or the secret: this output gets pasted into bug reports.
    char share[NET_URL_MAX + 16];
    netSync.shareUrl(share, sizeof(share));
    Serial.printf("net: id=%s wifi=%s pass=%s server=%s\n", netSync.deviceId(),
                  netSync.configured() ? netSync.wifiName() : "-",
                  netSync.hasPassword() ? "set" : "none", netSync.serverUrl());
    Serial.printf("net: status=%s code=%s share=%s fails=%u pending=%d\n",
                  netStatusName(netSync.status()), netSync.shareCode()[0] ? netSync.shareCode() : "-",
                  share[0] ? share : "-", (unsigned)netSync.failures(), netSync.dirty(pet) ? 1 : 0);
  } else {
    return false;
  }
  Serial.println("DONE");
  return true;
}
