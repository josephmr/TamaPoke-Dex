#pragma once
// Online Pokedex sync: the board uploads its Pokedex to the dex server
// (server/ in this repo) so it can be viewed and shared at <server>/d/<code>.
//
// SPLIT IN TWO, like link.cpp / linknow.cpp:
//   netsync.cpp  -- everything that can be tested without a radio: the config
//                   in NVS, the identity, the JSON, when to sync, what the reply
//                   means. Compiled into the emulator and every test.
//   netwifi.cpp  -- the board's transport: Wi-Fi, HTTPS, and the FreeRTOS task
//                   that runs them. The emulator links host_impl.cpp's stand-in
//                   instead, and tests replace gNetTransport outright.
//
// IDENTITY. deviceId is the eFuse base MAC: stable across reflashes and WIPE,
// and never shown publicly. deviceSecret is 128 random bits made once and kept
// in NVS; the server trusts the first secret it sees for an id and refuses any
// other, so knowing a MAC is not enough to write to somebody's Pokedex.
//
// The config lives in its OWN NVS namespace, "tpnet", not "tamapoke": it is
// device settings, not game data. WIPE (a clear() on "tamapoke") leaves it --
// a factory reset that forgot the Wi-Fi, or worse the secret, would orphan the
// board's online Pokedex -- and EXPORT never includes it, because an EXPORT
// block gets pasted into bug reports and the secret must not travel with it.
// NETFORGET is the deliberate way to clear it.
#include <stdint.h>
#include <stddef.h>

class Pet;

// The server a fresh board talks to. Change it to your own deployment before
// building, or set it per board with SYNCURL. No trailing slash.
#ifndef NET_DEFAULT_URL
#define NET_DEFAULT_URL "https://dex.sideboard.dev"
#endif

#define NET_SSID_MAX 32
#define NET_PASS_MAX 64
#define NET_URL_MAX 96
#define NET_BODY_MAX 1024
#define NET_RESP_MAX 256

// What the last (or current) attempt is doing. Stored in a uint8_t; append only.
enum : uint8_t {
  NET_IDLE = 0,      // never tried since boot
  NET_CONNECTING,    // joining the Wi-Fi
  NET_SENDING,       // HTTPS request in flight
  NET_OK,
  NET_ERR_NOCFG,     // no Wi-Fi configured
  NET_ERR_RADIO,     // the radio is in use by a LAN battle
  NET_ERR_JOIN,      // could not join the Wi-Fi (wrong password, out of range)
  NET_ERR_HTTP,      // joined, but the server could not be reached (DNS, TLS, timeout)
  NET_ERR_AUTH,      // the server refused this board's secret (401)
  NET_ERR_SLOW,      // rate limited (429): try later
  NET_ERR_SERVER,    // any other answer
  NET_STATUS_COUNT
};
const char *netStatusName(uint8_t s);   // short, upper case, for serial and the panel

// One request, copied in full into the transport so nothing it reads can change
// under it while the main loop carries on.
struct NetRequest {
  char ssid[NET_SSID_MAX + 1];
  char pass[NET_PASS_MAX + 1];
  char url[NET_URL_MAX + 24];     // base + "/api/v1/sync"
  char id[13];                    // 12 hex
  char secret[33];                // 32 hex
  char body[NET_BODY_MAX];
};
struct NetResult {
  uint8_t status;                 // NET_OK or NET_ERR_JOIN / NET_ERR_HTTP (transport-level)
  int http;                       // HTTP status, 0 if none
  char resp[NET_RESP_MAX];        // response body, truncated, NUL-terminated
};
// The transport. start() takes a copy and returns at once (false = busy);
// poll() returns true ONCE, when that request has finished, filling `out`;
// progress() says which phase a running request is in (NET_CONNECTING or
// NET_SENDING). Board: netwifi.cpp. Emulator: host_impl.cpp. Tests: their own.
struct NetTransport {
  bool (*start)(const NetRequest &req);
  bool (*poll)(NetResult &out);
  uint8_t (*progress)();
};
extern NetTransport gNetTransport;
// Hardware hooks, defined beside the transport: the eFuse MAC as 12 hex
// characters, and cryptographic randomness for the secret.
void netDeviceId(char out[13]);
void netFillRandom(uint8_t *buf, size_t n);

// Auto-sync spacing: at least this long after ANY attempt...
#define NET_AUTO_GAP_MS (15UL * 60 * 1000)
// ...and after consecutive failures, these (the last one repeats).
#define NET_BACKOFF_STEPS 3
extern const uint32_t NET_BACKOFF_MS[NET_BACKOFF_STEPS];

class NetSync {
public:
  // Opens "tpnet", loads the config, and makes the secret on first ever boot.
  // `fw` is FW_VERSION, which only the sketch defines; it must outlive this.
  void begin(const char *fw);
  bool configured() const { return ssid[0] != 0; }

  // Call every loop(). `idle` is "the panel is dimmed or off": the only time an
  // AUTOMATIC sync may start, so it never competes with play. `radioBusy` is
  // true while the radio belongs to someone else (a LAN battle).
  void poll(uint32_t nowMs, const Pet &pet, bool idle, bool radioBusy);

  // SYNC NOW, from the panel or the console. Ignores the auto-sync spacing but
  // not the radio. Returns the status it starts in (NET_CONNECTING on success).
  uint8_t syncNow(const Pet &pet, bool radioBusy);
  // Ask the server for a new share code (the old link stops working).
  uint8_t relinkNow(const Pet &pet, bool radioBusy);
  bool busy() const { return inFlight; }

  // console setters; each saves at once. Return false on a value too long.
  bool setSsid(const char *s);
  bool setPass(const char *s);
  bool setUrl(const char *s);
  // Erase the Wi-Fi, the server URL and the share code. The SECRET is kept on
  // purpose: the server only knows this board by it, and a new one would be
  // refused. (An admin can reset it server-side; see server/scripts/admin.js.)
  void forget();

  // The JSON body for `pet`. Public so tests check it byte for byte.
  size_t buildBody(const Pet &pet, char *out, size_t cap) const;
  // What changes the online Pokedex: registrations, shinies, badges, trainer
  // name, the current species. A sync is due when this differs from the value
  // the last successful sync carried. Level and stats are deliberately NOT in
  // it -- they ride along with any sync, but must not cause one every hour.
  static uint32_t fingerprint(const Pet &pet);
  bool dirty(const Pet &pet) const { return fingerprint(pet) != syncedFp; }

  // what the panel and NETINFO show
  uint8_t status() const;
  const char *wifiName() const { return ssid; }
  const char *serverUrl() const { return url; }
  const char *shareCode() const { return code; }       // "" until the first OK
  void shareUrl(char *out, size_t cap) const;          // "<url>/d/<code>" or ""
  const char *deviceId() const { return id; }
  uint32_t lastOkMs() const { return okMs; }           // 0 = not this boot
  uint32_t lastOkEpoch() const { return okEpoch; }     // RTC time of the last OK, 0 = never
  uint32_t failures() const { return failStreak; }
  bool hasPassword() const { return pass[0] != 0; }
  // the secret, for tests only: never print it
  const uint8_t *secretBytes() const { return secret; }

private:
  enum : uint8_t { REQ_SYNC = 0, REQ_RELINK };
  char ssid[NET_SSID_MAX + 1] = "";
  char pass[NET_PASS_MAX + 1] = "";
  char url[NET_URL_MAX + 1] = "";
  char code[12] = "";
  char id[13] = "";
  uint8_t secret[16] = { 0 };
  uint32_t syncedFp = 0;          // fingerprint the last OK sync carried (NVS "fp")
  uint32_t pendingFp = 0;         // ...and the one the request in flight carries
  uint8_t reqKind = REQ_SYNC;
  uint8_t last = NET_IDLE;
  bool inFlight = false;
  bool attempted = false;         // since boot; the first auto-sync need not wait
  uint32_t lastAttemptMs = 0;
  uint32_t okMs = 0;
  uint32_t okEpoch = 0;           // NVS "okt"
  uint32_t reqEpoch = 0;          // the RTC time the request in flight was made
  uint8_t failStreak = 0;
  bool opened = false;
  const char *fw = "";

  uint8_t start(const Pet &pet, bool radioBusy, uint8_t kind, uint32_t nowMs);
  void finish(const NetResult &r, uint32_t nowMs);
  void saveStr(const char *key, const char *v);
};

extern NetSync netSync;

// Console commands (WIFISSID, WIFIPASS, SYNCURL, SYNC, NETINFO, NETNEWLINK,
// NETFORGET). Returns true if `line` was one of them. `radioBusy` as above.
bool netSerialCommand(const char *line, const Pet &pet, bool radioBusy);

// Base64 (RFC 4648, padded). Returns the length written, 0 if it did not fit.
size_t netBase64(const uint8_t *in, size_t n, char *out, size_t cap);
