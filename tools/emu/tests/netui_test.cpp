// The online Pokedex in the SKETCH: the player card's ONLINE page, its QR, the
// SYNC NOW tap, the radio shared with LAN battles, and loop() starting an
// automatic sync only once the panel has dimmed. netsync_test covers the rules
// themselves; this covers the callers (CLAUDE.md trap 1: test the CALLER).
//
// A test that the QR actually SCANS needs a decoder; this one checks the
// version choice and that modules were drawn. Set NETUI_PPM=<path> to also
// write the page out and decode it with `zbarimg`.
#include "Arduino.h"
#include "Arduino_GFX_Library.h"
#include "Preferences.h"
#include "pet.h"
#include "party.h"
#include "link.h"
#include "netsync.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
uint32_t g_seed=3; FakeSerial Serial; FakeESP ESP; FakeWire Wire;
volatile int g_touchX=0,g_touchY=0; volatile bool g_touchDown=false;
void FakeESP::restart(){exit(0);}
int FakeSerial::available(){return 0;}
String FakeSerial::readStringUntil(char){return String("");}
void setup(); void render(); void loop(); void onTap(int16_t,int16_t); void onSwipe(int);
uint8_t uiCurrentScreen();
uint8_t qrVersionFor(size_t len);
void pickTap(int16_t x, int16_t y);
void pickDefault(uint8_t cap);
uint8_t squadCap(uint8_t idx, bool hard);
extern Arduino_Canvas *gfx;
extern Pet pet;
extern Link lan;
extern bool playerOpen, pickOpen, lanOpen, lanWantHost, pickHard, screenOff;
extern uint8_t playerPage, pickTrainer, pickPage, dimStage;
extern uint16_t squadMask;
extern uint32_t gFlushCalls, lastInteract;
extern int g_emuLinkNowBegins;
#define PICK_LAN 0xFF

static int bad=0;
static void ck(bool ok,const char*w){printf("%s  %s\n",ok?"PASS":"FAIL",w); if(!ok)bad++;}

// fake transport, as in netsync_test
static int starts = 0; static bool pending = false; static NetResult answer;
static bool fStart(const NetRequest &){ if (pending) return false; starts++; pending = true; return true; }
static bool fPoll(NetResult &o){ if (!pending || answer.status == 0xFF) return false; o = answer; pending = false; return true; }
static uint8_t fProgress(){ return NET_SENDING; }

static void openOnline(){
  playerOpen = true;
  // the ONLINE page is the last one; page there the way a player would
  playerPage = 0;
  // badges (one page per ladder), medals, then ONLINE: GYM_REGIONS + 1 swipes
  for (int i = 0; i < GYM_REGIONS + 1; i++) onSwipe(-1);
}

// dark pixels inside the QR's square (rows ONLINE_QR_TOP .. +168, centre column)
static int darkInQr(){
  const uint16_t *fb = gfx->buffer(); int n = 0;
  for (int y = 74; y < 74 + 168; y++) for (int x = 233 - 84; x < 233 + 84; x++)
    if (fb[y * 466 + x] == 0x0000) n++;
  return n;
}
static int whiteInQr(){
  const uint16_t *fb = gfx->buffer(); int n = 0;
  for (int y = 74; y < 74 + 168; y++) for (int x = 233 - 84; x < 233 + 84; x++)
    if (fb[y * 466 + x] == 0xFFFF) n++;
  return n;
}
static void writePpm(const char *path){
  FILE *f = fopen(path, "wb"); if (!f) return;
  fprintf(f, "P6\n466 466\n255\n");
  const uint16_t *fb = gfx->buffer();
  for (int i = 0; i < 466 * 466; i++) {
    uint16_t c = fb[i];
    unsigned char rgb[3] = { (unsigned char)((c >> 11) << 3), (unsigned char)(((c >> 5) & 63) << 2), (unsigned char)((c & 31) << 3) };
    fwrite(rgb, 1, 3, f);
  }
  fclose(f);
}

int main(){
  gNetTransport = { fStart, fPoll, fProgress };
  answer.status = 0xFF;
  setup();
  if (pet.awaitingStarter()) pet.chooseStarter(4);
  pet.dbgHatchAs(4, false);

  // --- the QR version table never hands the library a version too small ---
  {
    static const uint16_t CAP[11] = { 0, 17, 32, 53, 78, 106, 134, 154, 192, 230, 271 };
    bool ok = true;
    for (size_t len = 1; len <= 271; len++) {
      uint8_t v = qrVersionFor(len);
      if (!v || CAP[v] < len || (v > 1 && CAP[v - 1] >= len)) ok = false;
    }
    ck(ok, "qrVersionFor picks the smallest version that holds every length up to 271");
    ck(qrVersionFor(272) == 0, "and refuses anything longer rather than overflowing");
    ck(qrVersionFor(NET_URL_MAX + 3 + 11) != 0, "the longest share URL the board can hold has a version");
  }

  // --- not configured: the page says where to set it up, and has no button ---
  netSync.forget();
  openOnline();
  ck(playerOpen && playerPage == GYM_REGIONS + 1, "the ONLINE page is reachable by paging the player card");
  onSwipe(-1);
  ck(!playerOpen, "and it is the last page: one more swipe closes the card");
  openOnline();
  uint32_t asked = gFlushCalls;
  render();
  ck(gFlushCalls > asked, "it flushes");
  ck(darkInQr() < 50, "with no Wi-Fi set there is no QR");
  onTap(233, 327);
  ck(starts == 0 && !playerOpen, "and the button's spot just closes the card");

  // --- configured, synced: the QR appears ---
  netSerialCommand("WIFISSID Home", pet, false);
  netSerialCommand("WIFIPASS secretpw", pet, false);
  netSerialCommand("SYNCURL https://dex.example.org", pet, false);
  answer.status = NET_OK; answer.http = 200;
  snprintf(answer.resp, sizeof(answer.resp), "{\"shareCode\":\"K7QM-2XRA\"}");
  openOnline();
  onTap(233, 327);                         // SYNC NOW
  ck(starts == 1 && playerOpen, "SYNC NOW starts a sync and keeps the page open");
  loop();                                       // collects the answer
  ck(!strcmp(netSync.shareCode(), "K7QM-2XRA"), "loop() collects the reply");
  openOnline();
  render();
  int dark = darkInQr(), white = whiteInQr();
  ck(dark > 2000 && white > 2000, "the page now draws a QR (dark and light modules)");
  if (const char *p = getenv("NETUI_PPM")) { writePpm(p); printf("      wrote %s\n", p); }

  // --- the radio has one owner ---
  {
    answer.status = 0xFF;                       // the next request hangs in flight
    netSync.syncNow(pet, false);
    ck(netSync.busy(), "(a sync is in flight)");
    int before = g_emuLinkNowBegins;
    playerOpen = false; lanOpen = false;
    lanWantHost = true;
    pickTrainer = PICK_LAN; pickHard = false; pickPage = 0;
    pickDefault(squadCap(PICK_LAN, false));
    pickOpen = true;
    lan.begin(true, "T");
    pickTap(300, 366);                          // FIGHT -> lanOffer()
    ck(g_emuLinkNowBegins == before, "a LAN offer never touches the radio while a sync holds it");
    ck(lan.state == LINK_REFUSED, "and says so instead of hanging");
    answer.status = NET_OK; answer.http = 200;
    loop();
    ck(!netSync.busy(), "(the sync finished)");
    lanOpen = false; pickOpen = true; pickTrainer = PICK_LAN;
    lan.begin(true, "T");
    pickTap(300, 366);
    ck(g_emuLinkNowBegins == before + 1, "once it is done, the offer asks for the radio again");
    lan.state = LINK_OFF; lanOpen = false;
    ck(netSync.syncNow(pet, true) == NET_ERR_RADIO, "and while a LAN battle is live a sync is refused");
  }

  // --- loop() starts an AUTOMATIC sync only once the panel is dim ---
  {
    pet.dexReg[(250 - 1) >> 3] |= 1 << ((250 - 1) & 7); pet.dexChanged();   // something new
    ck(netSync.dirty(pet), "(a change is pending)");
    int before = starts;
    extern void emuAdvanceMs(uint64_t);
    emuAdvanceMs(NET_AUTO_GAP_MS + 1000);       // past the spacing
    screenOff = false;
    lastInteract = millis();
    loop();
    ck(dimStage == 0 && starts == before, "while the panel is lit and in use, no automatic sync");
    screenOff = true;
    loop();
    ck(starts == before + 1, "the panel going dark is when it syncs");
    loop();
    ck(!netSync.dirty(pet), "and the change is delivered");
    screenOff = false;
  }

  printf("%s\n", bad?"FAILURES":"all good");
  return bad?1:0;
}
