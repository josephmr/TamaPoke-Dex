// Online Pokedex sync, without a radio: netsync.cpp against a transport that
// records what it was asked to send and answers whatever the test says.
//
// What it pins:
//   * the body carries the Pokedex EXACTLY -- the base64 decodes back to
//     pet.dexReg / dexShinyReg byte for byte -- and fits its buffer even with
//     every bit set and every name at its longest;
//   * the identity: a secret made once, kept across a reload, a WIPE (which
//     clears only "tamapoke") and NETFORGET; never printed by NETINFO;
//   * WHEN it syncs: only configured, only idle, only with the radio free,
//     only when something changed, never twice in flight, 15 min apart, and
//     backing off 15 min -> 1 h -> 4 h on failure;
//   * what the reply means: the share code is stored, 401/429/500 become the
//     right status, and a failure leaves the change pending.
#include "Arduino.h"
#include "Preferences.h"
#include "pet.h"
#include "party.h"
#include "netsync.h"
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include <unistd.h>
uint32_t g_seed=11; FakeSerial Serial; FakeESP ESP; FakeWire Wire;
volatile int g_touchX=0,g_touchY=0; volatile bool g_touchDown=false; bool wasPressed=false;
static uint32_t g_ms = 1000;
uint32_t millis(){return g_ms;} void FakeESP::restart(){exit(0);}
int FakeSerial::available(){return 0;} String FakeSerial::readStringUntil(char){return String("");}
void sfxPlay(uint8_t){}

static int bad=0;
static void ck(bool ok,const char*w){printf("%s  %s\n",ok?"PASS":"FAIL",w); if(!ok)bad++;}

// ---- the fake transport --------------------------------------------------
static int starts = 0;
static NetRequest lastReq;
static bool pending = false;
static NetResult answer;
static bool fStart(const NetRequest &r){ if (pending) return false; lastReq = r; starts++; pending = true; return true; }
static bool fPoll(NetResult &o){ if (!pending || answer.status == 0xFF) return false; o = answer; pending = false; return true; }
static uint8_t fProgress(){ return NET_SENDING; }
static void reply(uint8_t status, int http, const char *body){
  answer.status = status; answer.http = http;
  snprintf(answer.resp, sizeof(answer.resp), "%s", body);
}
static void hold(){ answer.status = 0xFF; }   // the request stays in flight

// ---- helpers ---------------------------------------------------------------
static std::vector<uint8_t> unb64(const std::string &s){
  auto v=[](char c)->int{ if(c>='A'&&c<='Z')return c-'A'; if(c>='a'&&c<='z')return c-'a'+26;
    if(c>='0'&&c<='9')return c-'0'+52; if(c=='+')return 62; if(c=='/')return 63; return -1; };
  std::vector<uint8_t> o; uint32_t acc=0; int bits=0;
  for(char c: s){ if(c=='=')break; int x=v(c); if(x<0)return {}; acc=(acc<<6)|x; bits+=6;
    if(bits>=8){ bits-=8; o.push_back((uint8_t)(acc>>bits)); } }
  return o;
}
static std::string field(const std::string &json, const char *key){
  std::string k = std::string("\"") + key + "\":\"";
  size_t a = json.find(k); if (a == std::string::npos) return "";
  a += k.size(); size_t b = json.find('"', a);
  return json.substr(a, b - a);
}
static std::string capture(const char *line, const Pet &pet, bool radio=false){
  char path[] = "/tmp/tpnet_out_XXXXXX"; int fd = mkstemp(path);
  fflush(stdout); int saved = dup(fileno(stdout)); dup2(fd, fileno(stdout));
  bool was = netSerialCommand(line, pet, radio);
  fflush(stdout); dup2(saved, fileno(stdout)); close(saved);
  lseek(fd, 0, SEEK_SET); std::string out; char b[2048]; ssize_t n;
  while((n=read(fd,b,sizeof(b)))>0) out.append(b,(size_t)n);
  close(fd); remove(path);
  if (!was) out = "<not a net command>";
  return out;
}
static void pollFor(NetSync &ns, Pet &pet, uint32_t ms, bool idle=true, bool radio=false){
  g_ms += ms; ns.poll(g_ms, pet, idle, radio);
}
#define MIN (60UL*1000)
// registerSpecies() is private (hatch/evolve call it); set the bit as it does
static void reg(Pet &p, int d){ p.dexReg[(d-1)>>3] |= 1 << ((d-1)&7); p.dexChanged(); }

int main(){
  gNetTransport = { fStart, fPoll, fProgress };
  Pet pet; pet.begin();
  Party party; party.begin();
  pet.dbgHatchAs(25, false);
  pet.renameTrainer("ROLLI");

  // ===================== identity =====================
  uint8_t sec1[16];
  {
    NetSync ns; ns.begin("9.9");
    memcpy(sec1, ns.secretBytes(), 16);
    bool zero = true; for (int i=0;i<16;i++) if (sec1[i]) zero=false;
    ck(!zero, "a first boot makes a secret");
    ck(strlen(ns.deviceId())==12, "and the device id is 12 hex characters");
  }
  {
    NetSync ns; ns.begin("9.9");
    ck(!memcmp(sec1, ns.secretBytes(), 16), "the secret is the same after a reboot");
  }
  pet.factoryReset();                      // WIPE: clears "tamapoke" only
  {
    NetSync ns; ns.begin("9.9");
    ck(!memcmp(sec1, ns.secretBytes(), 16), "WIPE does not take the secret (own namespace)");
  }
  // the save backup must never carry it either
  ck(nvs().count("sec")==0 && nvs().count("ssid")==0, "and none of it lives in the game's namespace, so EXPORT cannot leak it");
  pet.begin(); pet.dbgHatchAs(25, false); pet.renameTrainer("ROLLI");

  // ===================== the body =====================
  // the global: the console commands act on it
  NetSync &ns = netSync; ns.begin("9.9");
  {
    reg(pet, 1); reg(pet, 151); reg(pet, DEX_COUNT);
    pet.dexShinyReg[0] |= 1;
    static char body[NET_BODY_MAX];
    size_t n = ns.buildBody(pet, body, sizeof(body));
    std::string j(body, n);
    ck(n > 0 && j.front()=='{' && j.back()=='}', "the body is one JSON object");
    auto c = unb64(field(j, "caught")), s = unb64(field(j, "shiny"));
    ck(c.size()==sizeof(pet.dexReg) && !memcmp(c.data(), pet.dexReg, c.size()),
       "caught decodes back to dexReg byte for byte");
    ck(s.size()==sizeof(pet.dexShinyReg) && !memcmp(s.data(), pet.dexShinyReg, s.size()),
       "and shiny to dexShinyReg");
    char want[32]; snprintf(want, sizeof(want), "\"dexCount\":%d", DEX_COUNT);
    ck(j.find(want)!=std::string::npos, "dexCount is the build's DEX_COUNT");
    ck(field(j,"trainer")=="ROLLI" && field(j,"fw")=="9.9", "trainer and firmware ride along");
    int regions = 0; for (size_t p=0; (p=j.find("\"easy\":",p))!=std::string::npos; p++) regions++;
    ck(regions==GYM_REGIONS, "one badge entry per ladder");
    ck(j.find("\"pet\":{\"dex\":25,")!=std::string::npos, "the live creature is in it");
  }
  {
    // the worst case still fits, so a full Pokedex can never be silently unsendable.
    // Never begin()'d, so it cannot write over the real pet's save.
    Pet big;
    big.dbgHatchAs(DEX_COUNT, true);
    memset(big.dexReg, 0xFF, sizeof(big.dexReg)); memset(big.dexShinyReg, 0xFF, sizeof(big.dexShinyReg));
    memset(big.trainerName, '"', sizeof(big.trainerName)-1);
    memset(big.nick, '\\', sizeof(big.nick)-1);
    static char body[NET_BODY_MAX];
    size_t n = ns.buildBody(big, body, sizeof(body));
    ck(n > 0 && n < sizeof(body), "a full dex with the longest, most-escaped names fits the buffer");
    std::string j(body, n);
    ck(j.find("\"trainer\":\"\\\"\\\"")!=std::string::npos, "quotes in a name are escaped");
    ck(j.find("\"nick\":\"\\\\\\\\")!=std::string::npos, "and backslashes");
    char tiny[64];
    ck(ns.buildBody(big, tiny, sizeof(tiny))==0 && tiny[0]==0, "a body that does not fit is refused, never truncated");
  }
  {
    Pet egg; egg.newEgg();                     // never begin()'d either
    static char body[NET_BODY_MAX];
    ns.buildBody(egg, body, sizeof(body));
    ck(strstr(body, "\"pet\":null")!=nullptr, "an egg is sent as no creature");
  }
  ck(pet.registeredCount() < 10, "(the scratch pets left the real Pokedex alone)");

  // ===================== the fingerprint =====================
  {
    uint32_t a = NetSync::fingerprint(pet);
    pet.ageMinutes += 5 * MINUTES_PER_LEVEL;      // five levels later
    ck(NetSync::fingerprint(pet)==a, "levelling up alone does not make a sync due");
    reg(pet, 200);
    ck(NetSync::fingerprint(pet)!=a, "a new species does");
    uint32_t b = NetSync::fingerprint(pet);
    pet.winBadge(1, 0, false);
    ck(NetSync::fingerprint(pet)!=b, "and so does a badge");
  }

  // ===================== when it syncs =====================
  reply(NET_OK, 200, "{\"shareCode\":\"K7QM-2XRA\",\"url\":\"x\"}");
  pollFor(ns, pet, MIN);
  ck(starts==0, "with no Wi-Fi set it never tries");
  ck(capture("WIFISSID My Home Net", pet).find("wifi name set")!=std::string::npos, "WIFISSID takes the rest of the line, spaces and all");
  ck(!strcmp(ns.wifiName(), "My Home Net"), "...as the network name");
  capture("WIFIPASS hunter2 hunter2", pet);

  pollFor(ns, pet, MIN, /*idle*/false);
  ck(starts==0, "never while the panel is lit (not idle)");
  pollFor(ns, pet, MIN, true, /*radio*/true);
  ck(starts==0, "never while a LAN battle holds the radio");

  hold();
  pollFor(ns, pet, MIN);
  ck(starts==1, "idle, configured and dirty: it starts");
  ck(ns.busy() && ns.status()==NET_SENDING, "and reports the transport's phase");
  ck(std::string(lastReq.url)==std::string(NET_DEFAULT_URL)+"/api/v1/sync", "to <server>/api/v1/sync");
  ck(!strcmp(lastReq.ssid,"My Home Net") && !strcmp(lastReq.pass,"hunter2 hunter2"), "with the configured Wi-Fi");
  ck(!strcmp(lastReq.id, ns.deviceId()) && strlen(lastReq.secret)==32, "and the id and secret");
  pollFor(ns, pet, NET_AUTO_GAP_MS * 2);
  ck(starts==1, "never a second request while one is in flight");

  reply(NET_OK, 200, "{\"shareCode\":\"K7QM-2XRA\",\"caughtCount\":5}");
  pollFor(ns, pet, 10);
  ck(!ns.busy() && ns.status()==NET_OK, "a 200 is OK");
  ck(!strcmp(ns.shareCode(), "K7QM-2XRA"), "and the share code is kept");
  char share[160]; ns.shareUrl(share, sizeof(share));
  ck(std::string(share)==std::string(NET_DEFAULT_URL)+"/d/K7QM-2XRA", "the share URL is <server>/d/<code>");
  ck(!ns.dirty(pet), "nothing is pending after a good sync");
  {
    NetSync again; again.begin("9.9");
    ck(!strcmp(again.shareCode(),"K7QM-2XRA") && !again.dirty(pet),
       "the code and the synced state survive a reboot (no needless sync at boot)");
  }

  pollFor(ns, pet, NET_AUTO_GAP_MS * 3);
  ck(starts==1, "nothing changed: no sync however long it waits");

  reg(pet, 300);
  pollFor(ns, pet, 1);
  // the last attempt was > 15 min ago here, so this one may go
  ck(starts==2, "a change syncs on the next idle moment once the gap has passed");
  reply(NET_OK, 200, "{\"shareCode\":\"K7QM-2XRA\"}"); pollFor(ns, pet, 10);

  reg(pet, 301);
  pollFor(ns, pet, NET_AUTO_GAP_MS - 60000);
  ck(starts==2, "but not inside 15 min of the last attempt");
  reply(NET_ERR_JOIN, 0, "");
  pollFor(ns, pet, 60000);
  ck(starts==3, "at 15 min it goes");
  pollFor(ns, pet, 10);
  ck(ns.status()==NET_ERR_JOIN && ns.failures()==1, "a failed join is reported");
  ck(ns.dirty(pet), "and the change stays pending");

  reply(NET_ERR_HTTP, 0, "");
  pollFor(ns, pet, NET_BACKOFF_MS[0]);
  ck(starts==4, "one failure: retry after 15 min");
  pollFor(ns, pet, 10);
  pollFor(ns, pet, NET_BACKOFF_MS[1] - 60000);
  ck(starts==4, "two failures: not before an hour");
  pollFor(ns, pet, 60000);
  ck(starts==5, "...and at an hour");
  pollFor(ns, pet, 10);
  pollFor(ns, pet, NET_BACKOFF_MS[2] - 60000);
  ck(starts==5, "three: not before four hours");
  pollFor(ns, pet, 60000);
  ck(starts==6, "...and at four");
  pollFor(ns, pet, 10);
  pollFor(ns, pet, NET_BACKOFF_MS[2]);
  ck(starts==7, "and four hours it stays");
  reply(NET_OK, 200, "{\"shareCode\":\"K7QM-2XRA\"}"); pollFor(ns, pet, 10);
  ck(ns.failures()==0 && !ns.dirty(pet), "a success clears the backoff");

  // statuses from the server
  struct { int http; uint8_t want; const char *what; } codes[] = {
    {401, NET_ERR_AUTH,   "401 is REFUSED (another board's secret)"},
    {429, NET_ERR_SLOW,   "429 is TOO SOON"},
    {500, NET_ERR_SERVER, "500 is SERVER ERROR"},
  };
  for (auto &c : codes) {
    reply(NET_OK, c.http, "{\"error\":\"x\"}");
    ck(ns.syncNow(pet, false)==NET_CONNECTING, "SYNC NOW starts regardless of the gap");
    pollFor(ns, pet, 10);
    ck(ns.status()==c.want, c.what);
  }
  ck(!strcmp(ns.shareCode(),"K7QM-2XRA"), "an error never touches the stored code");

  int before = starts;
  ck(ns.syncNow(pet, /*radio*/true)==NET_ERR_RADIO && starts==before, "SYNC NOW while a LAN battle is on is refused without touching the radio");

  // relink
  reply(NET_OK, 200, "{\"shareCode\":\"ZZZZ-2222\"}");
  ck(ns.relinkNow(pet, false)==NET_CONNECTING, "NETNEWLINK starts");
  ck(strstr(lastReq.url, "/api/v1/relink")!=nullptr, "at /api/v1/relink");
  pollFor(ns, pet, 10);
  ck(!strcmp(ns.shareCode(),"ZZZZ-2222"), "and takes the new code");
  reply(NET_OK, 200, "{\"shareCode\":\"<script>\"}");
  ns.relinkNow(pet, false); pollFor(ns, pet, 10);
  ck(!strcmp(ns.shareCode(),"ZZZZ-2222"), "a reply that is not a code is ignored");

  // ===================== the console =====================
  {
    std::string info = capture("NETINFO", pet);
    char sechex[33]; for (int i=0;i<16;i++) snprintf(sechex+2*i,3,"%02x",ns.secretBytes()[i]);
    ck(info.find("hunter2")==std::string::npos, "NETINFO never prints the password");
    ck(info.find(sechex)==std::string::npos, "or the secret");
    ck(info.find("pass=set")!=std::string::npos, "it only says one is set");
    ck(info.find("share=")!=std::string::npos && info.find("ZZZZ-2222")!=std::string::npos, "and prints the share link for the installer page to read");
  }
  {
    // hex forms: what the installer page sends, so edge spaces survive trim()
    capture("WIFISSIDX 20416220", pet);            // " Ab "
    ck(!strcmp(ns.wifiName(), " Ab "), "WIFISSIDX decodes hex, keeping edge spaces");
    ck(capture("WIFISSIDX 4", pet).find("ERR")!=std::string::npos, "and refuses odd-length hex");
    ck(capture("WIFISSIDX 0041", pet).find("ERR")!=std::string::npos, "and an embedded NUL");
    std::string longSsid(33, 'x');
    ck(capture(("WIFISSID " + longSsid).c_str(), pet).find("ERR")!=std::string::npos, "a 33-character SSID is refused");
    ck(capture("SYNCURL ftp://nope", pet).find("ERR")!=std::string::npos, "SYNCURL wants http(s)");
    capture("SYNCURL http://localhost:3000/", pet);
    ck(!strcmp(ns.serverUrl(),"http://localhost:3000"), "a trailing slash is dropped");
    ck(ns.shareCode()[0]==0 && ns.dirty(pet), "a new server forgets the old code and owes a full sync");
    ck(capture("NOTNET", pet)=="<not a net command>", "other commands pass through");
  }
  {
    capture("NETFORGET", pet);
    ck(!ns.configured() && !ns.hasPassword(), "NETFORGET drops the Wi-Fi");
    NetSync after; after.begin("9.9");
    ck(!after.configured(), "...for good");
    ck(!memcmp(sec1, after.secretBytes(), 16), "but never the secret: the server would refuse a new one");
  }

  printf("%s\n", bad?"FAILURES":"all good");
  return bad?1:0;
}
