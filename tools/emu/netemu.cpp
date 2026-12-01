// The emulator's transport for netsync.cpp, standing in for netwifi.cpp.
//
// It really sends: the request goes to the configured server with `curl`, on a
// thread, so the emulator can sync against a local dex server
// (`docker run -p 3000:3000 ...`, then `SYNCURL http://localhost:3000`) and
// the whole protocol -- body, headers, the reply, the share code -- is
// exercised end to end without a board. There is no Wi-Fi to join: the SSID
// only has to be set, as on the board, to count as configured.
//
// Tests that must not touch the network replace gNetTransport with their own.
#include "netsync.h"
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <random>
#include <string>
#include <thread>
#include <unistd.h>

static NetRequest gReq;
static NetResult gRes;
static std::atomic<bool> gBusy{false}, gDone{false};
static std::atomic<uint8_t> gPhase{NET_CONNECTING};

// A fixed, obviously fake MAC unless the environment says otherwise, so two
// emulators can act as two boards: TAMAPOKE_EMU_ID=0000000000b2
void netDeviceId(char out[13]) {
  const char *e = getenv("TAMAPOKE_EMU_ID");
  if (e && strlen(e) == 12) snprintf(out, 13, "%s", e);
  else snprintf(out, 13, "%s", "0000000000e1");
}

void netFillRandom(uint8_t *buf, size_t n) {
  std::random_device rd;
  for (size_t i = 0; i < n; i++) buf[i] = (uint8_t)rd();
}

// Shell-quotes for a single-quoted sh argument.
static std::string q(const char *s) {
  std::string o = "'";
  for (; *s; s++) {
    if (*s == '\'') o += "'\\''";
    else o += *s;
  }
  return o + "'";
}

static void run() {
  gPhase = NET_SENDING;
  char tmpl[] = "/tmp/tpnetXXXXXX";
  int fd = mkstemp(tmpl);
  if (fd < 0) { gRes.status = NET_ERR_HTTP; gRes.http = 0; gDone = true; gBusy = false; return; }
  (void)!write(fd, gReq.body, strlen(gReq.body));
  close(fd);
  std::string cmd = "curl -s -m 12 -o - -w '\\n%{http_code}' -X POST"
                    " -H 'Content-Type: application/json'"
                    " -H " + q((std::string("X-Device-Id: ") + gReq.id).c_str()) +
                    " -H " + q((std::string("Authorization: Bearer ") + gReq.secret).c_str()) +
                    " --data-binary @" + tmpl + " " + q(gReq.url) + " 2>/dev/null";
  std::string out;
  if (FILE *p = popen(cmd.c_str(), "r")) {
    char buf[512];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), p)) > 0) out.append(buf, n);
    pclose(p);
  }
  unlink(tmpl);
  size_t nl = out.rfind('\n');
  int code = nl == std::string::npos ? 0 : atoi(out.c_str() + nl + 1);
  std::string body = nl == std::string::npos ? "" : out.substr(0, nl);
  snprintf(gRes.resp, sizeof(gRes.resp), "%s", body.c_str());
  gRes.http = code;
  gRes.status = code > 0 ? NET_OK : NET_ERR_HTTP;
  memset(gReq.pass, 0, sizeof(gReq.pass));
  memset(gReq.secret, 0, sizeof(gReq.secret));
  gDone = true;
  gBusy = false;
}

static bool tStart(const NetRequest &req) {
  if (gBusy) return false;
  gReq = req;
  gDone = false;
  gBusy = true;
  gPhase = NET_CONNECTING;
  std::thread(run).detach();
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
