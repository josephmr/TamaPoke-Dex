// The board's transport for netsync.cpp: join the Wi-Fi, POST over HTTPS, turn
// the radio off again. NOT built into the emulator (host_impl.cpp stands in),
// exactly as linknow.cpp is not.
//
// ONE REQUEST RUNS IN ITS OWN FREERTOS TASK. Joining a network and a TLS
// handshake take 2-6 s, sometimes 15, and the loop task draws every frame and
// reads every touch: doing it there froze the panel for that long. The task
// owns a private copy of the request, writes the result into gRes, and sets
// gDone last; the main loop reads gRes only after seeing gDone. Nothing else
// is shared, so no lock is needed.
//
// The radio is shared with ESP-NOW (linknow.cpp). The sketch never lets the two
// overlap -- netSync refuses while a LAN battle is live, and LAN pairing refuses
// while a sync is in flight -- and both end with WiFi.mode(WIFI_OFF).
#include "netsync.h"
#include "netca.h"
#include <Arduino.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <esp_random.h>
#include <esp_mac.h>

#define NET_JOIN_TIMEOUT_MS 15000
#define NET_HTTP_TIMEOUT_MS 12000
#define NET_TASK_STACK 12288       // mbedTLS's handshake is stack-hungry

static NetRequest gReq;
static NetResult gRes;
static volatile bool gBusy = false;     // a task exists
static volatile bool gDone = false;     // ...and has finished; gRes is valid
static volatile uint8_t gPhase = NET_CONNECTING;

void netDeviceId(char out[13]) {
  uint8_t mac[6] = { 0 };
  esp_efuse_mac_get_default(mac);       // the factory base MAC, same on every boot
  snprintf(out, 13, "%02x%02x%02x%02x%02x%02x", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
}

void netFillRandom(uint8_t *buf, size_t n) {
  // Hardware RNG. True randomness needs RF or the bootloader's entropy source
  // running; this is called from setup(), after the bootloader seeded it.
  esp_fill_random(buf, n);
}

static void radioOff() {
  WiFi.disconnect(true, false);
  WiFi.mode(WIFI_OFF);
}

static void finishWith(uint8_t status, int http) {
  gRes.status = status;
  gRes.http = http;
  // scrub the credentials from this copy before anyone could look
  memset(gReq.pass, 0, sizeof(gReq.pass));
  memset(gReq.secret, 0, sizeof(gReq.secret));
  gDone = true;
}

static void netTask(void *) {
  gRes.resp[0] = 0;
  gPhase = NET_CONNECTING;
  WiFi.persistent(false);               // never write the credentials to the WiFi NVS too
  WiFi.mode(WIFI_STA);
  WiFi.begin(gReq.ssid, gReq.pass[0] ? gReq.pass : nullptr);
  uint32_t t0 = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - t0 < NET_JOIN_TIMEOUT_MS) vTaskDelay(pdMS_TO_TICKS(100));
  if (WiFi.status() != WL_CONNECTED) {
    radioOff();
    finishWith(NET_ERR_JOIN, 0);
    gBusy = false;
    vTaskDelete(nullptr);
    return;
  }

  gPhase = NET_SENDING;
  int code = 0;
  {
    // scoped: the clients must be destroyed (and their TLS buffers freed)
    // before the radio goes off
    bool tls = !strncmp(gReq.url, "https://", 8);
    WiFiClientSecure secure;
    WiFiClient plain;
    HTTPClient http;
    http.setTimeout(NET_HTTP_TIMEOUT_MS);
    http.setReuse(false);
    bool ok;
    if (tls) {
      secure.setCACert(NET_CA_PEM);
      ok = http.begin(secure, gReq.url);
    } else {
      ok = http.begin(plain, gReq.url);   // a local server while developing
    }
    if (ok) {
      http.addHeader("Content-Type", "application/json");
      http.addHeader("X-Device-Id", gReq.id);
      char auth[48];
      snprintf(auth, sizeof(auth), "Bearer %s", gReq.secret);
      http.addHeader("Authorization", auth);
      code = http.POST((uint8_t *)gReq.body, strlen(gReq.body));
      if (code > 0) {
        // the reply is small; read at most what fits, never a String of
        // whatever a misbehaving server cares to send
        WiFiClient *s = http.getStreamPtr();
        size_t n = 0;
        uint32_t r0 = millis();
        while (s && n + 1 < sizeof(gRes.resp) && millis() - r0 < 3000 &&
               (s->connected() || s->available())) {
          int c = s->read();
          if (c < 0) { vTaskDelay(pdMS_TO_TICKS(5)); continue; }
          gRes.resp[n++] = (char)c;
        }
        gRes.resp[n] = 0;
      }
      http.end();
    }
  }
  radioOff();
  // negative codes are HTTPClient's own: refused, DNS, TLS, timeout
  finishWith(code > 0 ? NET_OK : NET_ERR_HTTP, code > 0 ? code : 0);
  gBusy = false;
  vTaskDelete(nullptr);
}

static bool tStart(const NetRequest &req) {
  if (gBusy) return false;
  gReq = req;
  gDone = false;
  gBusy = true;
  gPhase = NET_CONNECTING;
  // core 0, beside the WiFi stack; the sketch's loop runs on core 1
  if (xTaskCreatePinnedToCore(netTask, "netsync", NET_TASK_STACK, nullptr, 1, nullptr, 0) != pdPASS) {
    gBusy = false;
    return false;
  }
  return true;
}

static bool tPoll(NetResult &out) {
  if (!gDone) return false;
  out = gRes;
  gDone = false;
  return true;
}

static uint8_t tProgress() { return gPhase; }

NetTransport gNetTransport = { tStart, tPoll, tProgress };
