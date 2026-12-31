// Touch panel for LightUsher. A tap sends "BTN:<id>" over USB; the program on the
// Mac acts on it and answers.
//
//   panel -> Mac   HELLO:houselights-panel:<version>:<board>:<layout hash>    every second (before program 36 the
//                  second word was another; LightUsher still accepts it)
//                  BTN:<id>
//                  WIFI:<state>:<address>:<network>  every 2 s (version 4): off, joining, ok, no-house, wrong-pin, locked
//                  #...                             notes for people, ignored by the Mac
//   Mac -> panel   HB:1 | HB:0                      every second; 0 = the Mac is not listening (panels off)
//                  ACK:<id>  ERR:<id>:<reason>
//                  ARM:<id>                        program 36: show Tap again for 3 seconds
//                  STATE:<id>:1 | 0                 draw this button lit or not
//                  LEVEL:@house:<0-100>             program 46: where the house lights are set. The tile @house opens
//                                                   a sheet of levels; a tap there sends BTN:@house=<level>
//                                                   Program 52: the same for @stage and for groups, @f.<number>
//                  LAYOUT  S<tab>... B<tab>...  END:<hash>    new buttons (layout.h); sent when the hashes differ
//                  NET:<network><tab><password><tab><address><tab><port><tab><PIN>   Wi-Fi to LightUsher; NET: = off.
//                                                   Version 26 also lets a PIN holder repair Wi-Fi from the panel's
//                                                   rescue AP after 2 minutes offline; on the normal LAN it needs X-Key.
//                  PRESS:<id>                       as if that button were tapped (for tests)
//                  TAP:<x>:<y>  SWIPE               as if the screen were touched there, or swiped up (for tests)
//                  TOUCHLOG:1 | 0                   print every touch reading (for finding touch problems)
//                  TIME:<unix seconds>:<UTC offset seconds>   the Mac's clock, for the lock screen (version 7)
//                  NAME:<name><tab><description>[<tab>house|booth]   name, description, and where it is (version 11, 13)
//                  LOCKPIN:<4 digits>  LOCKPIN:     set the lock PIN and turn the lock on, or turn it off (version 11)
//                  WEBPIN:<PIN>                     LightUsher's web remote PIN changed: use this one (version 11)
//                  MSG:<number><tab><text>  MSG:    a message from the booth, full screen until tapped (version 47; with every
//                                                   heartbeat, USB or Wi-Fi). The tap closes it at once and sends
//                                                   BTN:@seen=<number>, again and again until the Mac stops sending it
//                  FIND:1                           flash "Here" and the panel's name full screen for a few seconds,
//                                                   so it can be told from the others on the wall (version 43; USB or
//                                                   Wi-Fi). A touch ends it.
//                  KEY:<32 hex digits>              LightUsher's panel key, over USB only (version 25). Over Wi-Fi, program
//                                                   updates and the lock PIN, web PIN and place need X-Key: the HMAC-SHA256
//                                                   (key, challenge) in hex, for a challenge from GET /challenge. The key
//                                                   itself never goes over Wi-Fi.
//   panel -> Mac   ABOUT:<id><tab><name><tab><description><tab><house|booth><tab><ota|>   every 2 s (version 11; place
//                  from 13; "ota" from 18 when it can take a program over Wi-Fi). After a task-watchdog reset,
//                  append <tab>reset=task-wdt once, on the first ABOUT after a USB heartbeat (program 35);
//                  <tab>reset=panic after a crash.
//
// Over Wi-Fi (version 4, not with WIFI_FALLBACK) the panel asks LightUsher's web remote every second:
//   GET /api/panel?hash=<layout hash>&strips=1&v=<version>&board=<board>[&key=1][&rssi=<dBm>]   and   POST /api/panel/press <id>,
//   with the PIN in X-PIN,
// and the answers are the same lines as above. A USB link always comes first.
#include "board.h"

#include <Preferences.h>
#include <esp_system.h>
#if defined(BOARD_E32R40T)
#include <esp_heap_caps.h>
#endif
#include <esp_task_wdt.h>
#include <mbedtls/md.h>
#include <time.h>

#include "default_layout.h"
#include "ear.h"
#include "mac.h"
#include "splash_logo.h"
#include "ui.h"
#if WIFI_FALLBACK
#include <WiFi.h>
#include <WiFiUdp.h>

#include "osc.h"
#include "wifi_secrets.h"
// The direct OSC target for the Wi-Fi fallback; older wifi_secrets.h files use the two names tested below.
#if !defined(OSC_HOST_IP) && defined(LIGHTKEY_IP)
#define OSC_HOST_IP LIGHTKEY_IP
#define OSC_HOST_PORT LIGHTKEY_PORT
#endif
#else
#include <HTTPClient.h>
#include <Update.h>
#include <esp_ota_ops.h>
#include <esp_wifi.h>

#include <mutex>
#include <WebServer.h>
#include <WiFi.h>

#include "rooms.h"
#include "settings_page.h"
#endif

// Program 52: the stage and the groups with a fader on Live have the house lights' sheet of levels too.
// Program 48: a room panel switches its lights through a building hub by itself while LightUsher does not answer (rooms.h).
// Program 47: messages from the booth, full screen until tapped.
// (46: the tile @house, how bright the house lights are, with a sheet of levels; 45: a lit Panic says "Tap to
// undo"; 44: Blackout and Panic breathe red while on; 43: "Find this panel" and
// the 4" panel's sound-level bar; 42: the 2.8" panel dims in a dark room; 41: Wi-Fi signal and the next cue.)
static const char *VERSION = "54";
static const uint32_t LINK_LOST_MS = 4000, ACK_TIMEOUT_MS = 1500, SENT_MS = 700, FAILED_MS = 2500;

static bool loopWatchdogArmed;
// Said once in ABOUT after the panel restarted itself: "task-wdt" (its loop froze) or "panic" (it crashed).
static const char *reportRestart = nullptr;

// Only called on the Arduino loop task, including its synchronous web handlers. Never feed from a timer or the
// Wi-Fi worker: progress there must not hide a stuck touch loop. Setup deliberately runs before subscription.
static void feedLoopWatchdog() {
  if (loopWatchdogArmed) esp_task_wdt_reset();
}

static void startLoopWatchdog() {
  esp_task_wdt_config_t config = {};
  config.timeout_ms = 20000;
  config.trigger_panic = true;
  // Keep IDF's configured idle subscriptions; reconfigure must not silently remove them with a zero mask.
#if CONFIG_ESP_TASK_WDT_CHECK_IDLE_TASK_CPU0
  config.idle_core_mask |= 1U << 0;
#endif
#if CONFIG_ESP_TASK_WDT_CHECK_IDLE_TASK_CPU1
  config.idle_core_mask |= 1U << 1;
#endif
  // A failure here leaves the panel working without the watchdog: aborting would restart it over and over.
  esp_err_t result = esp_task_wdt_reconfigure(&config);
  if (result == ESP_ERR_INVALID_STATE) result = esp_task_wdt_init(&config);
  if (result != ESP_OK) { Serial.printf("#watchdog not started (%d)\n", (int)result); return; }
  result = esp_task_wdt_status(nullptr);
  if (result == ESP_ERR_NOT_FOUND) result = esp_task_wdt_add(nullptr);
  if (result != ESP_OK) { Serial.printf("#watchdog not started (%d)\n", (int)result); return; }
  loopWatchdogArmed = true;
  feedLoopWatchdog();
}

static Layout layout;
static uint32_t layoutHash;
static ui::Look looks[Layout::MAX_BUTTONS];
static uint32_t lookAt[Layout::MAX_BUTTONS];  // when the look was set
static bool lit[Layout::MAX_BUTTONS];
static std::string error;
static uint32_t errorAt, linkAt;
static bool linked, macListening, headerDirty;

// What the screen shows. The menu comes up with a swipe up from the bottom edge.
enum class Mode { Buttons, Menu, Settings, Clock, Pin, House, Note };
static Mode mode = Mode::Buttons;
static int currentPage;
// This panel's own settings, kept in its memory: a wall panel stands upright, one on a desk lies wide.
static bool upright, turned;
// Its own name ("Booth left") and a description, so several panels can be told apart (version 11).
static String panelName, panelAbout, panelId;
// Where it is: "house" or "booth". LightUsher gives each its own buttons (version 13).
static String panelRole = "house";
static const size_t NAME_LENGTH = 24, ABOUT_LENGTH = 60;

// The lock (version 7). After `lockMinutes` without a touch the screen becomes a dimmed clock. A touch then asks for
// the PIN when the PIN lock is on; without one the buttons come back but ignore touches for 2 seconds, so the touch
// that wakes the panel, or a brush against it, never fires anything. With the PIN lock on, the panel also starts locked.
static bool pinLock;
static String lockPin;  // 4 digits
// The key LightUsher gives a panel over USB (version 25). Only LightUsher and the panel know it: unlike the web
// remote's PIN, which phones know too, it is never sent to anyone over Wi-Fi except back to this panel.
static String panelKey;
static int lockMinutes;  // 0: never by itself
static const int LOCK_STEPS[] = {0, 1, 2, 5, 10, 15, 30, 60};
static const uint32_t WAKE_GUARD_MS = 2000, PIN_IDLE_MS = 30000, HOUSE_IDLE_MS = 6000;
// House: LightUsher's web remote PIN, typed on the panel after "Wrong PIN" (version 14), 4 to 8 digits, sent with OK.
// Mac: not a PIN but the Mac's address (version 49), on the same pad.
enum class PinFor { Unlock, Choose, Confirm, House, Mac };
static PinFor pinFor;
static std::string typed, chosen, pinNote;
static int wrongUnlocks;
static int keyDown = ui::NOWHERE;  // the PIN key under the finger, drawn lit until it lifts
static uint32_t pinWaitUntil, lastTouch, ignoreUntil;
static bool touchLog;  // TOUCHLOG:1 over USB: every reading is printed
static uint32_t menuShownAt;  // a fresh menu ignores touches for a moment, so a second swipe presses nothing in it
// The Mac's clock: local seconds since 1970 at millis() == clockAt. 0: not known yet.
static int64_t clockBase;
static uint32_t clockAt;

#if !WIFI_FALLBACK
// Wi-Fi to LightUsher. The settings come from the Mac over USB and stay in the panel's memory.
struct Net {
  String network, password, host, pin;
  uint16_t port = 7701;
  bool on() const { return network.length() > 0; }
};
static Net net;
static bool rescueOpen;
static String rescueSsid;
static uint32_t applyWifiAt;
static uint32_t joinSince, retryAt;
// Guards `net` and the Wi-Fi task's mailboxes: the task runs on the other core.
static std::mutex netLock;
static volatile bool pollNow;  // ask LightUsher now, not at the next second (a new PIN, new settings)
static bool wifiLinked;      // LightUsher answered over Wi-Fi in the last few seconds
static uint32_t wifiAt;
static const char *volatile wifiProblem = "no-house";  // set by the Wi-Fi task
// A room panel without LightUsher (rooms.h). The first two are guarded by `netLock` as well.
static std::vector<std::string> roomLights;  // empty: these are the show's buttons
static String hubPress, hubAddress;
static volatile bool hubWanted;  // nobody else answers
static bool hubLinked;
static uint32_t hubAt;
#endif

static int count() { return layout.buttons.size(); }

static ui::Link link() {
  if (linked) return macListening ? ui::Link::Ready : ui::Link::NotListening;
#if WIFI_FALLBACK
  if (WiFi.isConnected()) return ui::Link::Wifi;
#else
  if (wifiLinked) return ui::Link::Wifi;
  if (hubLinked) return ui::Link::Hub;
#endif
  return ui::Link::None;
}

// The cue GO starts next and its note (program 41: LightUsher sends "NEXT:<name>\t<note>" to a panel with GO), shown
// in place of the show's name. `nextKnown` false: no NEXT line yet, so the bar shows the show's name as before.
static bool nextKnown;
static std::string nextCue, nextNote;
static std::string barTitle() {
  if (!nextKnown) return "";
  if (nextCue.empty()) return words::tr("End of list");
  return std::string(words::tr("Next:")) + " " + nextCue + (nextNote.empty() ? "" : " - " + nextNote);
}

static std::string alert() {
  if (!error.empty()) return error;
  for (int i = 0; i < count(); i++)
    if (lit[i] && (layout.buttons[i].toggle() || layout.buttons[i].id == "@blackout" || layout.buttons[i].id == "@panic")) return words::spanish() ? "En uso: " + layout.buttons[i].label : layout.buttons[i].label + " is on";
  return "";
}

// LovyanGFX's turns, in quarters: 1 is how the board lies on a desk. 0 stands it up with the right edge (the USB port
// on the 4" board) at the bottom; 2 and 3 are those upside down. The show's "upside down" and the panel's own add up.
static int rotation() {
  bool flip = layout.upsideDown != turned;
  return upright ? (flip ? 2 : 0) : (flip ? 3 : 1);
}

// A finger as touchRead() gives it (turn 1) to where it is on the screen as it is turned now.
static void toScreen(int &x, int &y) {
  int ax = x, ay = y;
  switch (rotation()) {
    case 0: x = SCREEN_H - 1 - ay, y = ax; break;
    case 2: x = ay, y = SCREEN_W - 1 - ax; break;
    case 3: x = SCREEN_W - 1 - ax, y = SCREEN_H - 1 - ay; break;
  }
}

static ui::Info info();

// Minutes since midnight on the Mac's clock, or -1 when the panel has not been told the time.
static int minuteOfDay() {
  if (!clockBase) return -1;
  int64_t now = clockBase + (int64_t)((millis() - clockAt) / 1000);
  return (int)(((now % 86400) + 86400) % 86400 / 60);
}

static std::string clockText() {
  int m = minuteOfDay();
  if (m < 0) return "";
  char text[8];
  snprintf(text, sizeof text, "%d:%02d", (m / 60) % 12 ? (m / 60) % 12 : 12, m % 60);
  return text;
}

static std::string clockDate(bool shortForm) {
  if (!clockBase) return "";
  time_t now = (time_t)(clockBase + (int64_t)((millis() - clockAt) / 1000));
  struct tm date;
  if (!gmtime_r(&now, &date)) return "";  // clockBase already includes the Mac's UTC offset.
  char text[32];
  // "Sunday 27 December" / "Domingo 27 de diciembre"; short: "Sun 27 Dec" / "Dom 27 dic" (version 37).
  snprintf(text, sizeof text, words::spanish() && !shortForm ? "%s %d de %s" : "%s %d %s", words::day(date.tm_wday, shortForm),
           date.tm_mday, words::month(date.tm_mon, shortForm));
  return text;
}

// "WORSHIP is on", for the lock screen.
static std::string litText() {
  std::string names;
  int n = 0;
  for (int i = 0; i < count(); i++)
    if (lit[i]) names += (n++ ? ", " : "") + layout.buttons[i].label;
  if (!n) return "";
  return words::spanish() ? "En uso: " + names : names + (n > 1 ? " are on" : " is on");
}

static const char *pinTitle() {
  return pinFor == PinFor::Unlock   ? words::tr("Enter the PIN")
       : pinFor == PinFor::Choose   ? words::tr("Choose a 4-digit PIN")
       : pinFor == PinFor::House    ? words::tr("LightUsher web remote PIN")
                                    : words::tr("Enter it again");
}

// The 2.8" board's light sensor (an LDR on GPIO 34, beside the screen): a wall panel dims when the room goes dark, so
// it does not glow in a darkened sanctuary (program 42). The show's brightness stays the most; in the dark the screen
// goes down to a third of it. LightUsher can turn it off ("DIM:0"). Other boards have no sensor and never dim.
#if defined(BOARD_CYD28) && !defined(BOARD_CYD24)
#define HAS_LIGHT_SENSOR 1
#endif
static bool autoDim = true;
static float roomDark = 0;  // 0 = a lit room, 1 = dark, smoothed
static int shownLevel = -1;
static int screenLevel() {
  if (mode == Mode::Note) return 255;  // a message has to be noticed, in a dark room too
  int most = max(3, layout.brightness * 255 / 100 / (mode == Mode::Clock ? 2 : 1));
#if HAS_LIGHT_SENSOR
  if (autoDim) return max(3, (int)lroundf(most * (1.0f - 0.67f * roomDark)));
#endif
  return most;
}
static void setScreenLevel() {
  int level = screenLevel();
  if (level != shownLevel) lcd.setBrightness(level), shownLevel = level;
}
// Every quarter second: the room's light, smoothed over a few seconds so a passing shadow does not flicker the screen.
static void readRoom() {
#if HAS_LIGHT_SENSOR
  static uint32_t at, said;
  if (millis() - at < 250) return;
  at = millis();
  int raw = analogRead(34);  // higher in the dark
  float dark = constrain((raw - LIGHT_LIT) / float(LIGHT_DARK - LIGHT_LIT), 0.0f, 1.0f);
  roomDark += (dark - roomDark) * 0.08f;
  if (millis() - said > 10000) said = millis(), Serial.printf("#light raw=%d dark=%.2f level=%d\n", raw, roomDark, shownLevel);
  if (abs(screenLevel() - shownLevel) >= 3) setScreenLevel();
#endif
}

// The sheet of levels of the house lights' tile (version 46) or of a fader's (version 52), one at a time.
static int levelTile = -1;   // whose sheet was opened last; -1: none with these buttons
static int houseAsked = -1;  // the level tapped, until LightUsher has answered; -1: none
static uint32_t houseShownAt;
static void drawHouse(bool all = true) {
  if (levelTile >= 0) ui::houseSheet(lcd, layout.buttons[levelTile], houseAsked, all);
}
// The bar at the top is on the screen, with or without a sheet over the buttons.
static bool barShown() { return mode == Mode::Buttons || mode == Mode::Menu || mode == Mode::House; }

// A message from the booth (version 47): the whole screen, at full brightness, with a frame that flashes, whatever the
// panel was showing, its lock included. A tap closes it at once, so it never stands between somebody and Blackout; the
// panel then says so until LightUsher stops sending that message.
static const uint32_t NOTE_STEP_MS = 600, NOTE_GUARD_MS = 700, NOTE_AGAIN_MS = 1500;
static uint32_t noteNumber, noteSeen, noteAt, noteSaidAt;
static std::string noteText;
static int noteStep;
static bool noteOverLock;

static void drawAll() {
  for (auto &l : looks) l = ui::Look::Normal;
  lcd.setRotation(rotation());
  ui::resize(lcd.width(), lcd.height());
  shownLevel = -1, setScreenLevel();
  switch (mode) {
    case Mode::Settings: return ui::settings(lcd, info());
    case Mode::Clock:
      return ui::clock(lcd, clockText(), clockDate(false), clockDate(true), layout.title, litText(),
                       pinLock ? words::tr("Touch to unlock") : words::tr("Touch to wake"));
    case Mode::Pin:
      ui::addressKeys = pinFor == PinFor::Mac;
      if (ui::addressKeys) return ui::addressPad(lcd, words::tr("The Mac's IP"), typed);
      return ui::pinPad(lcd, pinTitle(), typed.size(), pinNote);
    case Mode::Note: return ui::note(lcd, noteText, noteStep % 2 == 0);
    default:
      ui::screen(lcd, layout, link(), alert(), looks, lit, currentPage, barTitle());
      if (mode == Mode::Menu) ui::menu(lcd, info());
      if (mode == Mode::House) drawHouse();
  }
}

static void show(Mode next) {
  mode = next;
  drawAll();
}

// "Find this panel" (version 43): FIND:1 from LightUsher flashes the whole screen between white and blue, at full
// brightness, with "Here" and the panel's name, for FIND_MS; then the screen is drawn as it was. Drawn straight onto
// the screen at each step, so anything else drawn meanwhile (a lit button, the bar) is covered at the next step.
static const uint32_t FIND_MS = 5000, FIND_STEP_MS = 350;
static bool finding;
static uint32_t findAt;
static int findStep = -1;

static void drawFind(int step) {
  bool white = step % 2 == 0;
  uint32_t back = white ? 0xFFFFFF : ui::INFO, fore = white ? ui::BACK : 0xFFFFFF;
  lcd.setBrightness(255);
  lcd.fillScreen(ui::rgb(back));
  lcd.setTextDatum(middle_center);
  lcd.setTextColor(ui::rgb(fore));
  lcd.setFont(&ui::fLabel);
  lcd.setTextSize(ui::big() ? 4 : 3);
  int middle = ui::H / 2 - (panelName.length() ? (ui::big() ? 24 : 16) : 0);
  lcd.drawString(words::tr("Here"), ui::W / 2, middle);
  lcd.setTextSize(1);
  if (panelName.length()) lcd.drawString(panelName.c_str(), ui::W / 2, middle + (ui::big() ? 66 : 48));
}

static void startFind() {
  Serial.println("#find");
  finding = true, findAt = millis(), findStep = -1;
}

static void endFind() {
  finding = false;
  drawAll();
}

static void serviceFind() {
  if (!finding) return;
  uint32_t age = millis() - findAt;
  if (age >= FIND_MS) return endFind();
  int step = age / FIND_STEP_MS;
  if (step != findStep) findStep = step, drawFind(step);
}

static void sayNoteSeen();

static void closeNote() {
  if (mode != Mode::Note) return;
  // A tap that was meant for the message must not press what was behind it.
  ignoreUntil = millis() + 400;
  show(noteOverLock ? Mode::Clock : Mode::Buttons);
}

// MSG:<number><tab><text> with every heartbeat while there is one; MSG: when there is none, or not any more.
static void onNote(const std::string &rest) {
  size_t tab = rest.find('\t');
  if (tab == std::string::npos) return closeNote();
  uint32_t number = strtoul(rest.c_str(), nullptr, 10);
  if (number == noteSeen) {
    if (millis() - noteSaidAt > NOTE_AGAIN_MS) sayNoteSeen();
    return;
  }
  if (mode == Mode::Note && number == noteNumber) return;
  if (mode != Mode::Note) noteOverLock = mode == Mode::Clock || (mode == Mode::Pin && pinFor == PinFor::Unlock);
  noteNumber = number, noteText = rest.substr(tab + 1), noteAt = millis(), noteStep = 0;
  typed = "", ui::okKey = false;
  Serial.printf("#message %lu\n", (unsigned long)number);
  show(Mode::Note);
}

static void tapNote() {
  if (millis() - noteAt < NOTE_GUARD_MS) return;  // a finger that was already on its way to a button has read nothing
  noteSeen = noteNumber;
  Serial.printf("#message %lu seen\n", (unsigned long)noteSeen);
  sayNoteSeen();
  closeNote();
}

static void serviceNote() {
  int step = (millis() - noteAt) / NOTE_STEP_MS;
  if (mode != Mode::Note || finding || step == noteStep) return;
  noteStep = step;
  ui::noteFrame(lcd, step % 2 == 0);
}

static bool useLayout(const std::string &text) {
  if (!layout.parse(text)) return false;
  layoutHash = Layout::hash(text);
  currentPage = 0;
  nextKnown = false;  // new buttons: the next cue comes again if this panel still has GO
  levelTile = houseAsked = -1;  // and so do the levels
  if (mode == Mode::House) mode = Mode::Buttons;
  for (auto &l : lit) l = false;
#if !WIFI_FALLBACK
  std::vector<std::string> ids;
  for (auto &b : layout.buttons) ids.push_back(b.id);
  {
    std::lock_guard<std::mutex> hold(netLock);
    roomLights = rooms::lightsOf(ids);
  }
#endif
  drawAll();
  return true;
}

static void setLook(int i, ui::Look look) {
  looks[i] = look;
  lookAt[i] = millis();
  if (mode == Mode::Buttons && i / ui::pageSize() == currentPage) ui::button(lcd, layout, i, look, lit[i], currentPage);
}

// Blackout and Panic breathe red while on (program 44): ten redraws a second of just those buttons on the page shown.
static bool breathes(int i) { return lit[i] && looks[i] == ui::Look::Normal && (layout.buttons[i].id == "@blackout" || layout.buttons[i].id == "@panic"); }
static void breathe() {
  static uint32_t at;
  if (mode != Mode::Buttons || millis() - at < 100) return;
  at = millis();
  ui::breath = (int)lroundf((1.0f - cosf((millis() % 2400) / 2400.0f * 2.0f * (float)PI)) * 50.0f);
  int first = currentPage * ui::pageSize(), last = std::min(count(), first + ui::pageSize());
  for (int i = first; i < last; i++)
    if (breathes(i)) ui::button(lcd, layout, i, looks[i], true, currentPage);
}

static void setLit(int i, bool on) {
  if (lit[i] == on) return;
  lit[i] = on;
  if (mode == Mode::Buttons && i / ui::pageSize() == currentPage) ui::button(lcd, layout, i, looks[i], on, currentPage);
  if (mode == Mode::Clock) drawAll();  // it tells what is on
  headerDirty = true;
}

static void fail(int i, const std::string &why) {
  if (i == levelTile) {
    houseAsked = -1;
    if (mode == Mode::House) show(Mode::Buttons);  // the tile and the bar say what went wrong
  }
  setLook(i, ui::Look::Failed);
  error = words::tr(why);  // reasons from the Mac or the Wi-Fi task are English; shown in Spanish when known
  errorAt = millis();
  headerDirty = true;
}

#if WIFI_FALLBACK
static bool sendWifi(int i) {
  static WiFiUDP udp;
  const Button &b = layout.buttons[i];
  bool turnOff = b.toggle() && lit[i];
  const char *p = (turnOff ? b.sendOff : b.send).c_str();
  if (!*p) return false;
  while (*p) {  // messages separated by ;
    feedLoopWatchdog();
    const char *end = strchr(p, ';');
    size_t len = end ? end - p : strlen(p);
    uint8_t packet[256];
    size_t n = oscEncode(p, len, packet, sizeof packet);
    if (!n || !udp.beginPacket(OSC_HOST_IP, OSC_HOST_PORT)) return false;
    udp.write(packet, n);
    if (!udp.endPacket()) return false;
    p += len + (end ? 1 : 0);
  }
  if (!b.group.empty())
    for (int k = 0; k < count(); k++)
      if (layout.buttons[k].group == b.group) setLit(k, k == i);
  if (b.toggle()) setLit(i, !turnOff);
  return true;
}
#endif

// A board can take a program over Wi-Fi when its memory has a second program slot: the 4" always, the 2.8" once
// its memory layout was changed over by an install over USB (version 18).
static bool canUpdate() { return esp_ota_get_next_update_partition(nullptr) != nullptr; }

static void onLine(const std::string &line, bool fromWifi = false);
static void tap(int x, int y);
static void untouch();
static void saveLook();
static void setAbout(const std::string &name, const std::string &about, const std::string &role = "");
static void swipeUp();

#if !WIFI_FALLBACK
static void loadNet() {
  feedLoopWatchdog();
  Preferences prefs;
  prefs.begin("net", true);
  feedLoopWatchdog();
  Net read;
  read.network = prefs.getString("network", "");
  read.password = prefs.getString("password", "");
  read.host = prefs.getString("host", "");
  read.pin = prefs.getString("pin", "");
  read.port = prefs.getUShort("port", 7701);
  prefs.end();
  feedLoopWatchdog();
  std::lock_guard<std::mutex> hold(netLock);
  net = read;
  pollNow = true;
}

// Why the last try to join the network failed (the Wi-Fi driver's reason), so the panel can tell a network it cannot
// find (out of reach, or 5 GHz only: these boards use 2.4 GHz) from a wrong password (version 16).
static volatile uint8_t joinFailure;

static const char *joinState() {
  switch (joinFailure) {
    case WIFI_REASON_NO_AP_FOUND: return "no-network";
    case WIFI_REASON_AUTH_FAIL:
    case WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT:
    case WIFI_REASON_HANDSHAKE_TIMEOUT:
    case WIFI_REASON_AUTH_EXPIRE: return "wrong-password";
    default: return "joining";
  }
}

static void startWifi() {
  feedLoopWatchdog();
  static bool listening;
  if (!listening) {
    listening = true;
    WiFi.onEvent([](WiFiEvent_t, WiFiEventInfo_t info) { joinFailure = info.wifi_sta_disconnected.reason; },
                 ARDUINO_EVENT_WIFI_STA_DISCONNECTED);
    WiFi.onEvent([](WiFiEvent_t, WiFiEventInfo_t) { joinFailure = 0; }, ARDUINO_EVENT_WIFI_STA_GOT_IP);
  }
  joinFailure = 0;
  wifiLinked = false;
  joinSince = retryAt = millis();
  if (rescueOpen) WiFi.softAPdisconnect(false), rescueOpen = false;
  feedLoopWatchdog();
  WiFi.disconnect(true);
  feedLoopWatchdog();
  if (!net.on()) {
    WiFi.mode(WIFI_OFF);
    feedLoopWatchdog();
    return;
  }
  WiFi.mode(WIFI_STA);
  feedLoopWatchdog();
  WiFi.setSleep(false);
  WiFi.setAutoReconnect(true);
  WiFi.begin(net.network.c_str(), net.password.c_str());
  feedLoopWatchdog();
}

// NET:<network> <password> <address> <port> <PIN>, separated by tabs. An empty network turns Wi-Fi off.
static void setNet(const std::string &rest) {
  std::vector<std::string> f(1);
  for (char c : rest)
    if (c == '\t') f.emplace_back();
    else f.back() += c;
  f.resize(5);
  feedLoopWatchdog();
  Preferences prefs;
  prefs.begin("net");
  feedLoopWatchdog();
  prefs.putString("network", f[0].c_str());
  feedLoopWatchdog();
  prefs.putString("password", f[1].c_str());
  feedLoopWatchdog();
  prefs.putString("host", f[2].c_str());
  feedLoopWatchdog();
  prefs.putUShort("port", f[3].empty() ? 7701 : atoi(f[3].c_str()));
  feedLoopWatchdog();
  prefs.putString("pin", f[4].c_str());
  feedLoopWatchdog();
  prefs.end();
  feedLoopWatchdog();
  loadNet();
  startWifi();
  Serial.println(net.on() ? "#wifi saved" : "#wifi off");
}

// LightUsher's web remote PIN changed; LightUsher tells the panel before it starts asking for the new one.
static void setHousePin(const String &pin) {
  feedLoopWatchdog();
  Preferences prefs;
  prefs.begin("net");
  feedLoopWatchdog();
  prefs.putString("pin", pin);
  feedLoopWatchdog();
  prefs.end();
  feedLoopWatchdog();
  {
    std::lock_guard<std::mutex> hold(netLock);
    net.pin = pin;
  }
  pollNow = true;
  Serial.println("#LightUsher PIN saved");
}

// LightUsher is at this address now: found on the network (mac.h) or typed on the panel. The rest stays as it is.
// One that was found is kept in the panel's memory only once LightUsher answers there (keepMac).
static bool macToKeep;

static void keepMac() {
  macToKeep = false;
  feedLoopWatchdog();
  Preferences prefs;
  prefs.begin("net");
  feedLoopWatchdog();
  prefs.putString("host", net.host);
  feedLoopWatchdog();
  prefs.putUShort("port", net.port);
  feedLoopWatchdog();
  prefs.end();
  feedLoopWatchdog();
}

static void setMac(const String &host, uint16_t port, bool typed) {
  // Known already. Not asked at once: with a wrong PIN every ask counts as a try, and LightUsher says this again and again.
  if (host == net.host && port == net.port) return;
  {
    std::lock_guard<std::mutex> hold(netLock);
    net.host = host, net.port = port;
  }
  if (typed) keepMac();
  else macToKeep = true;
  wifiProblem = "no-house", pollNow = true;  // whatever was wrong was at the other address
  Serial.printf("#mac at %s:%u\n", host.c_str(), port);
}

// Talking to LightUsher over Wi-Fi runs in a task of its own on the other core (version 15): a request can take a
// second or more, and the touch loop must never wait for it, or taps on the buttons and the PIN pad get lost.
// The touch loop leaves what to ask in `nextPoll` and taps in `pressQueue`; the task leaves LightUsher's answers in
// `inbox`, which the touch loop reads like lines from USB.
static String inbox, pressQueue, nextPoll;
static volatile bool usbLinked;  // linked, for the task: USB comes first, so it does not ask then

// One request; its answer goes to the inbox. Runs in the Wi-Fi task.
static bool askLightUsher(const String &path, const String &body, bool post) {
  String host, pin;
  uint16_t port;
  {
    std::lock_guard<std::mutex> hold(netLock);
    host = net.host, pin = net.pin, port = net.port;
  }
  HTTPClient http;
  http.setConnectTimeout(600);
  http.setTimeout(900);
  if (!http.begin("http://" + host + ":" + String(port) + path)) return false;
  http.addHeader("X-PIN", pin);
  int code = post ? http.POST(body) : http.GET();
  bool ok = code == 200;
  wifiProblem = ok ? "ok" : code == 401 ? "wrong-pin" : code == 429 ? "locked" : "no-house";
  if (ok) {
    String text = http.getString();
    std::lock_guard<std::mutex> hold(netLock);
    inbox += text;
    if (!text.endsWith("\n")) inbox += "\n";
  }
  http.end();
  return ok;
}

static void wifiTask(void *) {
  uint32_t lastPoll = 0;
  for (;;) {
    String press, path;
    bool online = WiFi.status() == WL_CONNECTED;
    {
      std::lock_guard<std::mutex> hold(netLock);
      online = online && net.on();
      press = pressQueue, pressQueue = "";
      // After a wrong PIN, ask only now and then: every ask counts as a wrong try, and LightUsher shuts a device
      // out for a minute after five. A new PIN typed on the panel asks at once.
      bool refused = !strcmp(wifiProblem, "wrong-pin") || !strcmp(wifiProblem, "locked");
      uint32_t every = refused ? 20000 : 1000;
      if (!usbLinked && (pollNow || millis() - lastPoll >= every)) path = nextPoll;
    }
    if (!online) {
      if (press.length()) {
        std::lock_guard<std::mutex> hold(netLock);
        inbox += "ERR:" + press + ":No Wi-Fi\n";
      }
      vTaskDelay(pdMS_TO_TICKS(200));
      continue;
    }
#if PANEL_EAR
    // A press, then a poll that is due, then the ear: the poll keeps the panel known to LightUsher, which is what keeps
    // LightUsher asking for the ear at all (review 9).
    String heard = usbLinked || press.length() || path.length() ? String() : ear::take();
#else
    String heard;
#endif
    if (press.length()) {
      if (!askLightUsher("/api/panel/press", press, true)) {
        std::lock_guard<std::mutex> hold(netLock);
        inbox += "ERR:" + press + ":LightUsher did not answer\n";
      }
    } else if (path.length()) {
      pollNow = false, lastPoll = millis();
      askLightUsher(path, "", false);
    } else if (heard.length()) {
      askLightUsher("/api/panel/ear", heard, true);
    } else {
      vTaskDelay(pdMS_TO_TICKS(20));
    }
  }
}

static String hmacHex(const String &key, const String &text);

static std::string randomHex() {
  char text[33];
  for (int i = 0; i < 4; i++) snprintf(text + i * 8, 9, "%08lx", (unsigned long)esp_random());
  return text;
}

// Talks to a building hub, in a task of its own: asking a Mac that is off takes the other one most of its time.
static void hubTask(void *) {
  static rooms::Hub hub;
  hub.now = [] { return (uint32_t)millis(); };
  hub.random = randomHex;
  hub.prove = [](const std::string &text) {
    String key;
    {
      std::lock_guard<std::mutex> hold(netLock);
      key = panelKey;
    }
    return std::string(hmacHex(key, text.c_str()).c_str());
  };
  hub.say = [](const std::string &line) {
    std::lock_guard<std::mutex> hold(netLock);
    inbox += (line + "\n").c_str();
  };
  hub.found = [](const std::string &address) {
    std::lock_guard<std::mutex> hold(netLock);
    inbox += ("HUBAT:" + address + "\n").c_str();
  };
  int calls = -1;  // where hubs say that they are there
  for (;;) {
    String press;
    {
      std::lock_guard<std::mutex> hold(netLock);
      hub.room(roomLights);
      hub.remember(hubAddress.c_str());
      press = hubPress, hubPress = "";
    }
    if (!hubWanted) {
      if (calls >= 0) close(calls), calls = -1;
      hub.step(false);
      vTaskDelay(pdMS_TO_TICKS(200));
      continue;
    }
    if (calls < 0 && (calls = socket(AF_INET, SOCK_DGRAM, 0)) >= 0) {
      sockaddr_in at = {};
      at.sin_family = AF_INET, at.sin_port = htons(rooms::PORT), at.sin_addr.s_addr = htonl(INADDR_ANY);
      if (bind(calls, (sockaddr *)&at, sizeof at)) close(calls), calls = -1;
    }
    char said[160], address[16];
    sockaddr_in from = {};
    socklen_t size = sizeof from;
    int n;
    while (calls >= 0 && (n = recvfrom(calls, said, sizeof said, MSG_DONTWAIT, (sockaddr *)&from, &size)) > 0) {
      if (inet_ntop(AF_INET, &from.sin_addr, address, sizeof address)) hub.call(address, std::string(said, n));
      size = sizeof from;
    }
    if (press.length()) hub.press(press.c_str());
    hub.step(true);
    vTaskDelay(pdMS_TO_TICKS(20));
  }
}

// In the touch loop: nobody at the kept address for a few seconds, so ask the network where LightUsher is.
static void serviceFinder() {
  static mac::Finder finder;
  static uint32_t alone;
  if (!finder.now) {
    finder.now = [] { return (uint32_t)millis(); };
    finder.random = randomHex;
    finder.prove = [](const std::string &text) { return std::string(hmacHex(panelKey, text.c_str()).c_str()); };
    finder.found = [](const std::string &address, uint16_t port) { setMac(address.c_str(), port, false); };
  }
  bool online = net.on() && WiFi.status() == WL_CONNECTED;
  if (linked || wifiLinked || !online) alone = millis();
  finder.step(panelKey.length() && millis() - alone > 4000, panelId.c_str(), ntohl((uint32_t)WiFi.localIP()), ntohl((uint32_t)WiFi.subnetMask()));
}

// In the touch loop: a room panel looks for a hub once LightUsher has been gone for a few seconds.
static void serviceHub() {
  static uint32_t alone;
  static bool started;
  if (linked || wifiLinked || WiFi.status() != WL_CONNECTED) alone = millis(), hubLinked = false;
  if (hubLinked && millis() - hubAt > LINK_LOST_MS) hubLinked = false;
  bool room;
  {
    std::lock_guard<std::mutex> hold(netLock);
    room = !roomLights.empty();
  }
  hubWanted = room && panelKey.length() && millis() - alone > 3000;
  if (hubWanted && !started) started = xTaskCreatePinnedToCore(hubTask, "hub", 6144, nullptr, 1, nullptr, 0) == pdPASS;
}

// In the touch loop: what to ask next, LightUsher's answers, and a wrong PIN on the screen.
static void pollWifi() {
  usbLinked = linked;
  static uint32_t lastPath;
  if (millis() - lastPath >= 500) {
    lastPath = millis();
    char start[96];
    snprintf(start, sizeof start, "/api/panel?hash=%08lx&strips=1&v=%s&board=%s&id=%s&name=", (unsigned long)layoutHash,
             VERSION, BOARD_NAME, panelId.c_str());
    String path = start;
    auto encode = [&path](const String &text) {
      for (char c : text) {
        if (isalnum((unsigned char)c)) path += c;
        else path += String("%") + "0123456789ABCDEF"[(c >> 4) & 15] + "0123456789ABCDEF"[c & 15];
      }
    };
    encode(panelName);
    path += "&about=";
    encode(panelAbout);
    path += "&role=" + panelRole;
    if (canUpdate()) path += "&ota=1";
    if (panelKey.length()) path += "&key=1";
    // How well it hears the network (program 41), so LightUsher can tell a weak spot from a failing panel.
    if (WiFi.status() == WL_CONNECTED) path += "&rssi=" + String(WiFi.RSSI());
    std::lock_guard<std::mutex> hold(netLock);
    nextPoll = path;
  }
  String text;
  {
    std::lock_guard<std::mutex> hold(netLock);
    text = inbox, inbox = "";
  }
  int at = 0;
  while (at < (int)text.length()) {
    int end = text.indexOf('\n', at);
    if (end < 0) end = text.length();
    std::string line(text.c_str() + at, end - at);
    if (!line.empty()) onLine(line, true);
    at = end + 1;
    feedLoopWatchdog();  // a large, finite inbox can contain many redraws or settings writes
  }
  // A wrong PIN stays on the screen; the rest shows as "Not connected".
  static const char *shown;
  if (!linked && (!strcmp(wifiProblem, "wrong-pin") || !strcmp(wifiProblem, "locked"))) {
    if (shown != wifiProblem || millis() - errorAt > FAILED_MS - 200) {
      error = !strcmp(wifiProblem, "wrong-pin") ? words::tr("Wrong LightUsher PIN: tap here") : words::tr("Too many wrong PINs, waiting");
      errorAt = millis(), shown = wifiProblem;
      headerDirty = true;
    }
  } else {
    shown = nullptr;
  }
}

// The ESP32's Wi-Fi can get stuck half way through joining (seen 21 Dec on the 2.8" panel, which joined at once after
// a restart). Not on the network for 30 seconds: start joining again.
static void keepJoining() {
  if (!net.on() || WiFi.status() == WL_CONNECTED) {
    joinSince = retryAt = millis();
    if (rescueOpen) {
      feedLoopWatchdog();
      WiFi.softAPdisconnect(false);
      feedLoopWatchdog();
      WiFi.mode(WIFI_STA);
      feedLoopWatchdog();
      rescueOpen = false;
      if (mode == Mode::Menu) drawAll();
    }
    return;
  }
  if (!rescueOpen && millis() - joinSince >= 120000) {
    // An SSID has at most 32 bytes. Use the ID when the name would not fit.
    String label = panelName.length() && panelName.length() <= 14 ? panelName : panelId;
    rescueSsid = String("LightUsher panel ") + label;
    if (rescueSsid.length() > 32) rescueSsid = String("LightUsher panel ") + panelId.substring(0, 14);
    feedLoopWatchdog();
    WiFi.mode(WIFI_AP_STA);
    feedLoopWatchdog();
    rescueOpen = WiFi.softAP(rescueSsid.c_str());
    feedLoopWatchdog();
    if (rescueOpen) {
      Serial.println("#wifi rescue open");
      if (mode == Mode::Menu) drawAll();
    }
  }
  // Trying the old network again can move the radio's channel and drop a phone that is using the rescue network to
  // set a new one, so not while one is connected.
  if (rescueOpen && WiFi.softAPgetStationNum() > 0) return (void)(retryAt = millis());
  if (millis() - retryAt < 30000) return;
  retryAt = millis();
  Serial.println("#wifi: joining again");
  feedLoopWatchdog();
  WiFi.disconnect();
  feedLoopWatchdog();
  WiFi.begin(net.network.c_str(), net.password.c_str());
  feedLoopWatchdog();
}

static void reportWifi() {
  static uint32_t lastReport;
  if (millis() - lastReport < 2000) return;
  lastReport = millis();
  const char *state = !net.on() ? "off" : WiFi.status() != WL_CONNECTED ? joinState() : wifiProblem;
  String address = WiFi.status() == WL_CONNECTED ? WiFi.localIP().toString() : String("");
  Serial.printf("WIFI:%s:%s:%s\n", state, address.c_str(), net.network.c_str());
}
#endif

// The message `noteSeen` was tapped; LightUsher stops sending it once it has heard this.
static void sayNoteSeen() {
  std::string id = "@seen=" + std::to_string(noteSeen);
#if !WIFI_FALLBACK
  if (!linked) {
    std::lock_guard<std::mutex> hold(netLock);
    if (pressQueue.length()) return;  // a button's tap goes first; this is said again
    pressQueue = id.c_str();
    noteSaidAt = millis();
    return;
  }
#endif
  Serial.printf("BTN:%s\n", id.c_str());
  noteSaidAt = millis();
}

// `id`: what to send, the button's own unless a level of the house lights is asked for.
static void sendPress(int i, const std::string &id) {
  // Do not let rapid taps in transit count as a confirmation before ARM is visible.
  for (int j = 0; j < count(); j++) {
    if (looks[j] == ui::Look::Pressed) return;
  }
  for (int j = 0; j < count(); j++) {
    if (looks[j] == ui::Look::Armed) setLook(j, ui::Look::Normal);
  }
  error = "";
  headerDirty = true;
  switch (link()) {
    case ui::Link::None:  // never queue a press: it could fire minutes later
      fail(i, words::tr("No connection to the Mac"));
      break;
#if WIFI_FALLBACK
    case ui::Link::Wifi:
      if (sendWifi(i)) setLook(i, ui::Look::Sent);
      else fail(i, words::tr("Wi-Fi send failed"));
      break;
#else
    case ui::Link::Wifi:
      setLook(i, ui::Look::Pressed);
      {
        std::lock_guard<std::mutex> hold(netLock);
        pressQueue = id.c_str();  // the Wi-Fi task sends it; the answer lights the button
      }
      break;
    case ui::Link::Hub:
      setLook(i, ui::Look::Pressed);
      {
        std::lock_guard<std::mutex> hold(netLock);
        hubPress = id.c_str();
      }
      break;
#endif
    default:
      setLook(i, ui::Look::Pressed);
      Serial.printf("BTN:%s\n", id.c_str());
  }
}

static void press(int i) {
  // A tile with levels opens its sheet; without the Mac it says so at once, like any other button.
  if (!layout.buttons[i].hasLevels() || link() == ui::Link::None) return sendPress(i, layout.buttons[i].id);
  // Not while a press is on its way (version 53): the sheet would hide how it ends, and a level in it could take its place.
  for (int j = 0; j < count(); j++)
    if (looks[j] == ui::Look::Pressed) return;
  levelTile = i, houseAsked = -1, houseShownAt = lastTouch = millis();
  show(Mode::House);
}

static void closeHouse() {
  show(Mode::Buttons);
  if (houseAsked >= 0) setLook(levelTile, ui::Look::Pressed);  // still on its way: the tile says how it ends
}

// Where a tile's lights are set now, from LightUsher: its number and its strip, and its sheet if that is open.
static void setLevel(int i, int level) {
  Button &b = layout.buttons[i];
  bool asked = i == levelTile && houseAsked >= 0;
  level = std::max(0, std::min(100, level));
  if (level == b.level && !asked) return;
  b.level = level;
  if (asked) houseAsked = -1;
  ui::houseStrip(b);
  if (mode == Mode::House && i == levelTile) drawHouse(false);
  if (mode == Mode::Buttons && i / ui::pageSize() == currentPage) ui::button(lcd, layout, i, looks[i], lit[i], currentPage);
}

// The panel's own words in LightUsher's language, "en" or "es" (version 37), kept for the next start-up.
static void setLanguage(const std::string &code) {
  bool spanish = code == "es";
  if (spanish == words::spanish()) return;
  words::spanish() = spanish;
  feedLoopWatchdog();
  Preferences prefs;
  prefs.begin("panel");
  feedLoopWatchdog();
  prefs.putString("lang", spanish ? "es" : "en");
  feedLoopWatchdog();
  prefs.end();
  feedLoopWatchdog();
  Serial.printf("#language %s\n", spanish ? "es" : "en");
  drawAll();
}

static void onLine(const std::string &line, bool fromWifi) {
  static std::string incoming;
  static bool receiving;
  if (line == "LAYOUT") {
    incoming = "", receiving = true;
    return;
  }
  if (receiving && line.size() > 1 && line[1] == '\t') {
    if (incoming.size() + line.size() < Layout::MAX_TEXT) incoming += line + "\n";
    return;
  }
  if (!fromWifi && line == "SWIPE") return swipeUp();
  if (line.rfind("TIME:", 0) == 0) {
    long long unix = 0, offset = 0;
    sscanf(line.c_str() + 5, "%lld:%lld", &unix, &offset);
    if (unix > 1600000000) clockBase = unix + offset, clockAt = millis();
    return;
  }
  size_t a = line.find(':');
  if (a == std::string::npos) return;
  std::string kind = line.substr(0, a), rest = line.substr(a + 1);
  if (kind == "END" && receiving) {
    receiving = false;
    if (Layout::hash(incoming) != strtoul(rest.c_str(), nullptr, 16) || !useLayout(incoming)) {
      Serial.println("#layout rejected");
      return;
    }
    feedLoopWatchdog();
    Preferences prefs;
    prefs.begin("panel");
    feedLoopWatchdog();
    prefs.putString("layout", incoming.c_str());
    feedLoopWatchdog();
    prefs.end();
    feedLoopWatchdog();
    Serial.println("#layout saved");
    return;
  }
  if (kind == "HB") {
#if !WIFI_FALLBACK
    if (fromWifi) {
      if (!wifiLinked) headerDirty = true;
      wifiLinked = true, wifiAt = millis();
      if (macToKeep) keepMac();
      return;
    }
#endif
    bool up = rest == "1";
    if (!linked || up != macListening) headerDirty = true;
    linked = true, macListening = up, linkAt = millis();
    return;
  }
#if !WIFI_FALLBACK
  if (kind == "HUBAT") {
    if (rest.size() < 7 || rest.size() > 15 || hubAddress == rest.c_str()) return;
    {
      std::lock_guard<std::mutex> hold(netLock);
      hubAddress = rest.c_str();
    }
    feedLoopWatchdog();
    Preferences prefs;
    prefs.begin("panel");
    prefs.putString("hub", hubAddress);
    prefs.end();
    feedLoopWatchdog();
    return;
  }
  if (kind == "HUB" && fromWifi) {
    if (linked || wifiLinked) return;  // LightUsher is back, and answers now
    if (!hubLinked) headerDirty = true, Serial.println("#hub: linked");
    hubLinked = true, hubAt = millis();
    return;
  }
#endif
  if (kind == "LANG") return setLanguage(rest);
  if (kind == "DIM") {
    bool on = rest != "0";
    if (on != autoDim) autoDim = on, setScreenLevel();
    return;
  }
  if (kind == "FIND") {
    if (rest == "1") startFind();
    return;
  }
  if (kind == "MSG") return onNote(rest);
  if (kind == "NEXT") {
    size_t tab = rest.find('\t');
    std::string cue = rest.substr(0, tab), note = tab == std::string::npos ? "" : rest.substr(tab + 1);
    if (!nextKnown || cue != nextCue || note != nextNote) nextKnown = true, nextCue = cue, nextNote = note, headerDirty = true;
    return;
  }
  if (kind == "EAR") {
#if PANEL_EAR
    if (rest == "1") ear::want();
#endif
    return;
  }
  if (!fromWifi && kind == "TOUCHLOG") {
    touchLog = rest == "1";
    return;
  }
  if (!fromWifi && kind == "TAP") {
    int x = 0, y = 0;
    sscanf(rest.c_str(), "%d:%d", &x, &y);
    tap(x, y);
    delay(120);  // as if the finger lifted
    untouch();
    return;
  }
  if (!fromWifi && kind == "PRESS") {
    for (int i = 0; i < count(); i++)
      if (layout.buttons[i].id == rest) press(i);
    return;
  }
#if !WIFI_FALLBACK
  if (!fromWifi && kind == "WEBPIN") return setHousePin(rest.c_str());
  if (!fromWifi && kind == "KEY") {
    bool hex = rest.size() == 32 && std::all_of(rest.begin(), rest.end(), [](char c) { return isxdigit((unsigned char)c); });
    if (!hex) return (void)Serial.println("#key refused: not 32 hex digits");
    if (panelKey == rest.c_str()) return;
    {
      std::lock_guard<std::mutex> hold(netLock);
      panelKey = rest.c_str();
    }
    feedLoopWatchdog();
    Preferences prefs;
    prefs.begin("panel");
    feedLoopWatchdog();
    prefs.putString("key", panelKey);
    feedLoopWatchdog();
    prefs.end();
    feedLoopWatchdog();
    Serial.println("#key kept");
    return;
  }
  if (!fromWifi && kind == "LOCKPIN") {
    bool digits = rest.size() == 4 && std::all_of(rest.begin(), rest.end(), [](char c) { return isdigit((unsigned char)c); });
    if (!rest.empty() && !digits) return (void)Serial.println("#lock PIN refused: not 4 digits");
    pinLock = digits, lockPin = rest.c_str();
    saveLook();
    // "Set and lock": a new PIN locks the panel now, so it can be tried at once (version 22).
    if (digits) return show(Mode::Clock);
    if (mode == Mode::Settings) drawAll();
    return;
  }
  if (!fromWifi && kind == "NAME") {
    std::vector<std::string> f(1);
    for (char c : rest)
      if (c == '\t') f.emplace_back();
      else f.back() += c;
    f.resize(3);
    setAbout(f[0], f[1], f[2]);
    return;
  }
  if (!fromWifi && kind == "NET") {
    setNet(rest);
    return;
  }
#endif
  size_t b = rest.find(':');
  std::string id = rest.substr(0, b), extra = b == std::string::npos ? "" : rest.substr(b + 1);
  if (id[0] == '@') id = id.substr(0, id.find('='));  // the Wi-Fi task's own errors name what was sent, level and all
  for (int i = 0; i < count(); i++) {
    if (layout.buttons[i].id != id) continue;
    if (kind == "ARM" && (id == "@blackout" || id == "@panic")) {
      for (int j = 0; j < count(); j++)
        if (looks[j] == ui::Look::Armed) setLook(j, ui::Look::Normal);
      setLook(i, ui::Look::Armed);
    } else if (kind == "ACK") {
      setLook(i, ui::Look::Sent);
      if (i == levelTile && houseAsked >= 0) setLevel(i, houseAsked);
    } else if (kind == "ERR") {
      fail(i, extra.empty() ? "Not sent" : extra);
    } else if (kind == "LEVEL" && layout.buttons[i].hasLevels()) {
      // Not while a tap is on its way: this may still be the level from before it.
      if (looks[i] != ui::Look::Pressed) setLevel(i, atoi(extra.c_str()));
    } else if (kind == "STATE") {
      setLit(i, extra == "1");
    }
  }
}

static void readSerial() {
  static std::string line;
  // A host can keep RX nonempty indefinitely. Leave time for touch, Wi-Fi mailboxes and the web page;
  // keep partial lines across passes so splitting a layout or command here does not change the protocol.
  uint32_t started = millis();
  size_t remaining = 256;
  while (remaining && millis() - started < 2 && Serial.available() > 0) {
    int received = Serial.read();
    if (received < 0) break;
    --remaining;
    char c = (char)received;
    if (c == '\n' || c == '\r') {
      if (!line.empty()) onLine(line);
      line = "";
    } else if (line.size() < 1000) {
      line += c;
    }
  }
}

static ui::Info info() {
  ui::Info i;
  i.version = VERSION, i.board = BOARD_NAME, i.upright = upright, i.turned = turned;
  i.pinLock = pinLock, i.lockMinutes = lockMinutes;
  i.name = panelName.c_str();
  static const char *months = "JanFebMarAprMayJunJulAugSepOctNovDec";
  const char *date = __DATE__;  // "Dec 21 2026"
  if (strstr(months, std::string(date, 3).c_str())) i.built = std::string(date, 3) + " " + std::to_string(atoi(date + 4));
  i.connection = linked ? (macListening ? words::tr("Connected by USB") : words::tr("USB: the Mac is not listening"))
               : link() == ui::Link::Wifi ? words::tr("Connected over Wi-Fi")
               : link() == ui::Link::Hub  ? words::tr("The Mac is off: using the hub") : words::tr("Not connected");
#if !WIFI_FALLBACK
  if (link() == ui::Link::None && net.on() && WiFi.status() == WL_CONNECTED && !strcmp(wifiProblem, "no-house"))
    i.connection = std::string(words::tr("No answer from the Mac at ")) + net.host.c_str();
  if (rescueOpen) {
    i.connection = std::string(words::spanish() ? "Conéctate a " : "Join ") + rescueSsid.c_str();
    i.wifi = words::spanish() ? "Abre 192.168.4.1" : "Open 192.168.4.1";
  }
  else if (!net.on()) i.wifi = words::tr("Wi-Fi off");
  else if (WiFi.status() != WL_CONNECTED) {
    const char *why = joinState();
    bool es = words::spanish();
    i.wifi = !strcmp(why, "no-network")       ? std::string(es ? "Wi-Fi: no se encuentra " : "Wi-Fi: cannot find ") + net.network.c_str() + (es ? " (¿2.4 GHz?)" : " (2.4 GHz?)")
           : !strcmp(why, "wrong-password") ? std::string(es ? "Wi-Fi: contraseña incorrecta para " : "Wi-Fi: wrong password for ") + net.network.c_str()
                                             : std::string(es ? "Wi-Fi: conectando a " : "Wi-Fi: joining ") + net.network.c_str();
  }
  else {
    // The address first: on a small screen the end of the line is what gets cut.
    i.wifi = std::string("Wi-Fi ") + WiFi.localIP().toString().c_str() + " (" + net.network.c_str() + ")";
    if (!wifiLinked && !hubLinked && strcmp(wifiProblem, "ok") && strcmp(wifiProblem, "no-house")) i.wifi += std::string(", ") + wifiProblem;
  }
#endif
  return i;
}

// Printable letters only, cut to `most` bytes at a whole UTF-8 letter.
static String tidy(const std::string &text, size_t most) {
  std::string s;
  for (char c : text)
    if ((unsigned char)c >= 32 && c != 127) s += c;
  if (s.size() > most) {
    s.resize(most);
    while (!s.empty() && ((unsigned char)s.back() & 0xC0) == 0x80) s.pop_back();
    if (!s.empty() && ((unsigned char)s.back() & 0xC0) == 0xC0) s.pop_back();
  }
  return s.c_str();
}

static void setAbout(const std::string &name, const std::string &about, const std::string &role) {
  panelName = tidy(name, NAME_LENGTH), panelAbout = tidy(about, ABOUT_LENGTH);
  if (!role.empty()) panelRole = role == "booth" ? "booth" : "house";
  feedLoopWatchdog();
  Preferences prefs;
  prefs.begin("panel");
  feedLoopWatchdog();
  prefs.putString("name", panelName);
  feedLoopWatchdog();
  prefs.putString("about", panelAbout);
  feedLoopWatchdog();
  prefs.putString("role", panelRole);
  feedLoopWatchdog();
  prefs.end();
  feedLoopWatchdog();
  Serial.printf("#name %s\n", panelName.c_str());
  if (mode == Mode::Menu) drawAll();
}

static void reportAbout() {
  static uint32_t last;
  if (millis() - last < 2000) return;
  last = millis();
  // Wait for a host heartbeat so a restart while USB is closed does not consume the one-time report.
  const char *restarted = linked ? reportRestart : nullptr;
  Serial.printf("ABOUT:%s\t%s\t%s\t%s\t%s%s%s\n", panelId.c_str(), panelName.c_str(), panelAbout.c_str(), panelRole.c_str(),
                canUpdate() ? "ota" : "", restarted ? "\treset=" : "", restarted ? restarted : "");
  if (restarted) reportRestart = nullptr;
}

static void saveLook() {
  feedLoopWatchdog();
  Preferences prefs;
  prefs.begin("panel");
  feedLoopWatchdog();
  prefs.putBool("upright", upright);
  feedLoopWatchdog();
  prefs.putBool("turned", turned);
  feedLoopWatchdog();
  prefs.putBool("pinLock", pinLock);
  feedLoopWatchdog();
  prefs.putString("lockPin", lockPin);
  feedLoopWatchdog();
  prefs.putUChar("lockMin", lockMinutes);
  feedLoopWatchdog();
  prefs.end();
  feedLoopWatchdog();
  Serial.printf("#screen %s%s, PIN lock %s, lock after %d min\n", upright ? "portrait" : "landscape",
                turned ? ", upside down" : "", pinLock ? "on" : "off", lockMinutes);
}

// The same digit over and over (0000), counting up or down (1234, 4321, 7890), or a shorter run repeated (1212):
// refused as a new lock PIN (version 12), as LightUsher does.
static bool easyPin(const std::string &pin) {
  int n = pin.size();
  if (n < 2) return false;
  bool up = true, down = true;
  for (int i = 1; i < n; i++) {
    int step = ((pin[i] - pin[i - 1]) % 10 + 10) % 10;
    up = up && step == 1, down = down && step == 9;
  }
  for (int unit = 1; unit < n; unit++) {
    if (n % unit) continue;
    bool same = true;
    for (int i = unit; i < n && same; i++) same = pin[i] == pin[i % unit];
    if (same) return true;
  }
  return up || down;
}

static void startPin(PinFor purpose) {
  pinFor = purpose, typed = "", pinNote = "", ui::okKey = false;
  show(Mode::Pin);
}

// The Mac's address by hand, when the panel cannot find it (another part of the network). It starts with this network's.
static void startMac() {
  startPin(PinFor::Mac);
#if !WIFI_FALLBACK
  std::string near = WiFi.status() == WL_CONNECTED ? WiFi.localIP().toString().c_str() : net.host.c_str();
  typed = near.substr(0, near.rfind('.') + 1);
  ui::addressTyped(lcd, typed);
#endif
}

static void wake() {
  if (pinLock) return startPin(PinFor::Unlock);
  ignoreUntil = millis() + WAKE_GUARD_MS;
  show(Mode::Buttons);
}

static void stepLock(int by) {
  int n = sizeof LOCK_STEPS / sizeof *LOCK_STEPS, at = 0;
  while (at < n - 1 && LOCK_STEPS[at] < lockMinutes) at++;
  lockMinutes = LOCK_STEPS[constrain(at + by, 0, n - 1)];
}

// Where Cancel (or waiting too long) goes back to.
static Mode pinLeaves() {
  return pinFor == PinFor::Unlock ? Mode::Clock : pinFor == PinFor::House ? Mode::Buttons : Mode::Settings;
}

// The web remote PIN pad shows OK once 4 digits are in.
static void refreshOk() {
  bool want = pinFor == PinFor::House && typed.size() >= 4;
  if (ui::okKey != want) ui::okKey = want, ui::key(lcd, ui::KEY_CANCEL, false);
}

static void macKey(int key) {
  if (key == ui::KEY_DONE) {
#if !WIFI_FALLBACK
    if (mac::valid(typed)) setMac(typed.c_str(), net.port, true), error = "", headerDirty = true;
#endif
    typed = "", ui::okKey = false;
    return show(Mode::Buttons);
  }
  if (key == ui::KEY_BACK) {
    if (!typed.empty()) typed.pop_back();
  } else {
    typed = mac::type(typed, key == ui::KEY_CANCEL ? '.' : (char)('0' + key - ui::KEY_0));
  }
  bool whole = mac::valid(typed);
  if (whole != ui::okKey) ui::okKey = whole, ui::key(lcd, ui::KEY_DONE, false);
  ui::addressTyped(lcd, typed);
}

static void pinKey(int key) {
  if (key == ui::NOWHERE) return;
  if (pinFor == PinFor::Mac) return macKey(key);
  if (key == ui::KEY_CANCEL && pinFor == PinFor::House && typed.size() >= 4) {
#if !WIFI_FALLBACK
    setHousePin(typed.c_str());
    wifiProblem = "no-house", error = "", headerDirty = true;  // tried again at the next ask, within a second
#endif
    typed = "", ui::okKey = false;
    return show(Mode::Buttons);
  }
  if (key == ui::KEY_CANCEL) return typed = "", ui::okKey = false, show(pinLeaves());
  if (pinFor == PinFor::Unlock && pinWaitUntil && (int32_t)(millis() - pinWaitUntil) < 0) {
    pinNote = words::tr("Too many wrong PINs. Wait a minute");
    return ui::pinDots(lcd, 0, pinNote);
  }
  bool hadNote = !pinNote.empty();
  pinWaitUntil = 0, pinNote = "";
  if (hadNote) ui::pinDots(lcd, typed.size(), "");
  if (key == ui::KEY_BACK) {
    if (!typed.empty()) typed.pop_back();
    ui::pinDots(lcd, typed.size(), "");
    return refreshOk();
  }
  if (pinFor == PinFor::House) {  // up to 8 digits, sent with OK
    if (typed.size() < 8) typed += (char)('0' + key - ui::KEY_0);
    ui::pinDots(lcd, typed.size(), "");
    return refreshOk();
  }
  typed += (char)('0' + key - ui::KEY_0);
  if (typed.size() < 4) return ui::pinDots(lcd, typed.size(), "");
  std::string entered = typed;
  typed = "";
  switch (pinFor) {
    case PinFor::Unlock:
      if (entered == lockPin.c_str()) {
        wrongUnlocks = 0;
        Serial.println("#unlocked");
        return show(Mode::Buttons);
      }
      if (++wrongUnlocks >= 5) wrongUnlocks = 0, pinWaitUntil = millis() + 60000;
      pinNote = pinWaitUntil ? words::tr("Too many wrong PINs. Wait a minute") : words::tr("Wrong PIN");
      break;
    case PinFor::Choose:
      if (easyPin(entered)) {
        pinNote = words::tr("Too easy to guess. Try another");
        break;
      }
      chosen = entered, pinFor = PinFor::Confirm;
      break;
    case PinFor::House:
    case PinFor::Mac: break;  // sent with OK, above
    case PinFor::Confirm:
      if (entered != chosen) {
        pinFor = PinFor::Choose, pinNote = words::tr("They did not match. Try again");
        break;
      }
      pinLock = true, lockPin = entered.c_str();
      saveLook();
      return show(Mode::Settings);
  }
  drawAll();
}

// A tap at x, y on the screen as it is turned now.
static void tap(int x, int y) {
  if (finding) return endFind();  // the touch that found it does nothing else
  if (mode == Mode::Note) return tapNote();
  if (mode == Mode::Clock) return wake();
  if (mode == Mode::Pin) {
    int k = ui::keyAt(x, y);
    if (k != ui::NOWHERE) ui::key(lcd, k, true), keyDown = k;
    return pinKey(k);
  }
  if (mode == Mode::Buttons) {
    int i = ui::buttonAt(x, y, count(), currentPage);
    if ((int32_t)(millis() - ignoreUntil) < 0) return (void)Serial.println("#tap ignored: just woke up");
    Serial.printf("#tap x=%d y=%d %s\n", x, y, i < 0 ? "(no button)" : layout.buttons[i].id.c_str());
    if (i >= 0) press(i);
    return;
  }
  if (mode == Mode::House) {
    int k = ui::houseAt(x, y), i = levelTile;
    if (millis() - houseShownAt < 500) return;  // the finger that opened it may bounce
    Serial.printf("#tap x=%d y=%d house %d\n", x, y, k);
    lastTouch = millis();
    if (k == ui::HOUSE_CLOSE || i < 0) return closeHouse();
    if (k == ui::NOWHERE) return;
    for (int j = 0; j < count(); j++)
      if (looks[j] == ui::Look::Pressed) return;  // one at a time, also another tile's
    houseAsked = ui::HOUSE_LEVELS[k - ui::HOUSE_LEVEL];
    drawHouse(false);
    return sendPress(i, layout.buttons[i].id + "=" + std::to_string(houseAsked));
  }
  if (mode == Mode::Menu && millis() - menuShownAt < 500) return;
  int s = mode == Mode::Menu ? ui::menuAt(x, y) : ui::settingsAt(x, y);
  Serial.printf("#tap x=%d y=%d spot %d\n", x, y, s);
  switch (s) {
    case ui::MENU_SETTINGS: return show(Mode::Settings);
    case ui::MENU_LOCK: return show(Mode::Clock);
    // LightUsher's web remote PIN, typed here at any time (version 16), not only after "Wrong PIN".
    case ui::MENU_PIN: return startPin(PinFor::House);
    case ui::MENU_MAC: return startMac();
    case ui::MENU_CLOSE:
    case ui::SET_DONE: return show(Mode::Buttons);
    case ui::SET_WIDE:
    case ui::SET_UPRIGHT:
      if (upright == (s == ui::SET_UPRIGHT)) return;
      upright = s == ui::SET_UPRIGHT;
      break;
    case ui::SET_NORMAL:
    case ui::SET_TURNED:
      if (turned == (s == ui::SET_TURNED)) return;
      turned = s == ui::SET_TURNED;
      break;
    case ui::SET_PIN_OFF:
      if (!pinLock) return;
      pinLock = false, lockPin = "";
      break;
    case ui::SET_PIN_ON: return startPin(PinFor::Choose);
    case ui::SET_SOONER: stepLock(-1); break;
    case ui::SET_LATER: stepLock(1); break;
    default: return;
  }
  saveLook();
  drawAll();
}

// The finger lifted: a lit PIN key goes back to normal.
static void untouch() {
  if (mode == Mode::Pin && keyDown != ui::NOWHERE) ui::key(lcd, keyDown, false);
  keyDown = ui::NOWHERE;
}


static void swipeUp() {
  if (finding) return endFind();
  if (mode != Mode::Buttons) return;
  menuShownAt = millis();
  Serial.println("#menu");
  show(Mode::Menu);
}

#if !WIFI_FALLBACK
// The settings page at the panel's Wi-Fi address (settings_page.h). GET /settings reads them, POST changes them; both
// need the PIN of LightUsher's web remote in X-PIN. Five wrong PINs lock it for a minute.
static WebServer page(80);
static bool pageStarted;
static uint32_t lockedUntil;
static int wrongPins;

static String quoted(const std::string &s) {
  String out = "\"";
  for (char c : s) {
    if (c == '"' || c == '\\') out += '\\';
    if ((unsigned char)c >= 32) out += c;
  }
  return out + "\"";
}

static bool pinOk() {
  if (lockedUntil && (int32_t)(millis() - lockedUntil) < 0) {
    page.send(429, "text/plain", "Too many wrong PINs. Try again in a minute.");
    return false;
  }
  lockedUntil = 0;
  if (net.pin.isEmpty()) {
    page.send(403, "text/plain", "Choose a PIN for the web remote in LightUsher, then set up the panel's Wi-Fi again.");
    return false;
  }
  if (page.header("X-PIN") == net.pin) return wrongPins = 0, true;
  if (++wrongPins >= 5) wrongPins = 0, lockedUntil = millis() + 60000;
  page.send(401, "text/plain", "Wrong PIN");
  return false;
}

// Program updates and the settings that guard the panel (its lock PIN, the web PIN it uses, where it is) also need the
// key LightUsher gave it over USB (version 25), so knowing the web remote's PIN is not enough to change them.
// LightUsher proves it has the key without sending it: it asks for a challenge (random, for one use, within a minute)
// and answers with HMAC-SHA256(key, challenge). Someone with only the PIN who pretends to be a panel never learns it.
static String challenge;
static uint32_t challengeAt;

static String hmacHex(const String &key, const String &text) {
  uint8_t out[32];
  mbedtls_md_hmac(mbedtls_md_info_from_type(MBEDTLS_MD_SHA256), (const uint8_t *)key.c_str(), key.length(),
                  (const uint8_t *)text.c_str(), text.length(), out);
  String hex;
  char pair[3];
  for (uint8_t v : out) snprintf(pair, sizeof pair, "%02x", v), hex += pair;
  return hex;
}

static void sendChallenge() {
  if (!pinOk()) return;
  challenge = randomHex().c_str(), challengeAt = millis();
  page.send(200, "text/plain", challenge);
}

enum class KeyCheck { Ok, NoKey, Wrong };

// Uses up the challenge either way.
static KeyCheck checkKey() {
  String asked = challenge;
  challenge = "";
  if (panelKey.isEmpty()) return KeyCheck::NoKey;
  if (asked.isEmpty() || millis() - challengeAt > 60000) return KeyCheck::Wrong;
  return page.header("X-Key") == hmacHex(panelKey, asked) ? KeyCheck::Ok : KeyCheck::Wrong;
}

static bool keyAnswer(KeyCheck result) {
  if (result == KeyCheck::Ok) return wrongPins = 0, true;
  if (result == KeyCheck::NoKey) {
    page.send(403, "text/plain", "Plug this panel into LightUsher by USB once; after that LightUsher can change this over Wi-Fi");
    return false;
  }
  if (++wrongPins >= 5) wrongPins = 0, lockedUntil = millis() + 60000;
  page.send(401, "text/plain", "Only LightUsher can change that: use Remote, Touch panels, or the panel's own Settings");
  return false;
}

static bool keyOk() { return keyAnswer(checkKey()); }

// The interface receiving the request decides the authority: AP clients only need the web PIN.
// A LAN client must prove possession of the panel key via the usual one-use challenge.
static bool fromRescue() { return rescueOpen && page.client().localIP() == WiFi.softAPIP(); }

static void scanWifi() {
  if (!pinOk()) return;
  // Only on the rescue network. The synchronous core scan can wait 60 s; use an asynchronous scan with a 10 s
  // foreground deadline instead, leaving margin inside the 20 s loop watchdog timeout.
  if (!fromRescue()) return page.send(403, "text/plain", "Finding networks works on the panel's own setup network only");
  feedLoopWatchdog();
  int found = WiFi.scanNetworks(true, true);
  feedLoopWatchdog();
  uint32_t started = millis();
  while (found == WIFI_SCAN_RUNNING && millis() - started < 10000) {
    delay(10);
    found = WiFi.scanComplete();
  }
  if (found == WIFI_SCAN_RUNNING) {
    esp_wifi_scan_stop();
    WiFi.scanDelete();
    feedLoopWatchdog();
    return page.send(503, "text/plain", "Finding networks timed out. Try again.");
  }
  feedLoopWatchdog();
  if (found < 0) {
    WiFi.scanDelete();
    return page.send(503, "text/plain", "Could not find networks. Try again.");
  }
  String json = "[";
  for (int n = 0, added = 0; n < found && added < 16; n++) {
    String name = WiFi.SSID(n);
    if (name.isEmpty()) continue;
    if (added++) json += ',';
    json += quoted(name.c_str());
  }
  WiFi.scanDelete();
  page.send(200, "application/json", json + "]");
}

static void changeWifi() {
  if (!pinOk()) return;
  if (!fromRescue() && !keyOk()) return;
  if (!page.hasArg("network") || !page.hasArg("password"))
    return page.send(400, "text/plain", "Network and password are required");
  String network = page.arg("network"), password = page.arg("password");
  if (network.isEmpty() || network.length() > 32 || password.length() > 63 ||
      (password.length() && password.length() < 8))
    return page.send(400, "text/plain", "Use a network of up to 32 bytes and a password of 8 to 63 characters");
  feedLoopWatchdog();
  Preferences prefs;
  prefs.begin("net");
  feedLoopWatchdog();
  // Both or neither: if the second write fails, put the first back, so the panel never keeps a new network name with
  // the old password (second review, finding 6).
  String oldNetwork = prefs.getString("network", ""), oldPassword = prefs.getString("password", "");
  bool saved = prefs.putString("network", network);
  feedLoopWatchdog();
  if (saved) saved = prefs.putString("password", password);
  feedLoopWatchdog();
  if (!saved) {
    prefs.putString("network", oldNetwork);
    feedLoopWatchdog();
    prefs.putString("password", oldPassword);
    feedLoopWatchdog();
  }
  prefs.end();
  feedLoopWatchdog();
  if (!saved) return page.send(500, "text/plain", "Could not save Wi-Fi settings; the old ones are kept");
  {
    std::lock_guard<std::mutex> hold(netLock);
    net.network = network, net.password = password;
  }
  // Let the response reach the phone before changing interfaces. Keep host, port and PIN intact.
  applyWifiAt = millis() + 1000;
  page.send(200, "text/plain", "Saved. The panel is joining the new network.");
}

static void sendSettings() {
  ui::Info i = info();
  String json = String("{\"upright\":") + (upright ? "true" : "false") + ",\"turned\":" + (turned ? "true" : "false") +
                ",\"pinLock\":" + (pinLock ? "true" : "false") + ",\"lockMinutes\":" + lockMinutes +
                ",\"version\":" + quoted(i.version) + ",\"board\":" + quoted(i.board) +
                ",\"connection\":" + quoted(i.connection) + ",\"wifi\":" + quoted(i.wifi) +
                ",\"rescue\":" + (fromRescue() ? "true" : "false") +
                ",\"name\":" + quoted(panelName.c_str()) + ",\"about\":" + quoted(panelAbout.c_str()) +
                ",\"id\":" + quoted(panelId.c_str()) + ",\"built\":" + quoted(i.built) + ",\"role\":" + quoted(panelRole.c_str()) + "}";
  page.send(200, "application/json", json);
}

static void changeSettings() {
  if (!pinOk()) return;
  bool newPlace = page.hasArg("role") && page.arg("role").length() && page.arg("role") != panelRole;
  if ((page.hasArg("lockPin") || page.hasArg("housePin") || newPlace) && !keyOk()) return;
  bool lockNow = false;
  if (page.hasArg("lockPin")) {
    String pin = page.arg("lockPin");
    bool digits = pin.length() == 4;
    for (char c : pin) digits = digits && isdigit((unsigned char)c);
    if (pin.length() && !digits) return page.send(400, "text/plain", "The panel's PIN is 4 digits");
    if (easyPin(pin.c_str())) return page.send(400, "text/plain", "That PIN is too easy to guess (like 1234, 4321, 0000 or 1212). Choose another");
    pinLock = pin.length() > 0, lockPin = pin;
    lockNow = pinLock;  // a new PIN locks the panel at once (version 22)
  }
  if (page.hasArg("housePin") && page.arg("housePin").length() >= 4) setHousePin(page.arg("housePin"));
  if (page.hasArg("name") || page.hasArg("about") || page.hasArg("role"))
    setAbout((page.hasArg("name") ? page.arg("name") : panelName).c_str(), (page.hasArg("about") ? page.arg("about") : panelAbout).c_str(),
             page.hasArg("role") ? page.arg("role").c_str() : "");
  if (page.hasArg("upright")) upright = page.arg("upright") == "1";
  if (page.hasArg("turned")) turned = page.arg("turned") == "1";
  if (page.hasArg("lockMinutes")) lockMinutes = page.arg("lockMinutes").toInt(), stepLock(0);  // the nearest step up
  saveLook();
  if (lockNow) show(Mode::Clock);
  else if (mode != Mode::Pin) drawAll();
  sendSettings();
}

// A new program over Wi-Fi (version 9): POST /update with the program file (firmware.bin) as the body and the PIN in
// X-PIN. Written to the spare half of the memory and checked before the panel restarts into it; anything wrong and it
// keeps running the old one. Only the 4" board has the room: the 2.8" one is updated over USB.

static bool updating, updateRefused;
static KeyCheck updateKey;

static void updateScreen(const char *text, int percent) {
  int w = ui::W - 80, x = 40, y = ui::H / 2 + 10;
  lcd.fillScreen(ui::rgb(ui::BACK));
  lcd.setFont(&ui::fTitle);
  lcd.setTextDatum(middle_center);
  lcd.setTextColor(ui::rgb(ui::TEXT));
  lcd.drawString(text, ui::W / 2, y - 34);
  lcd.fillSmoothRoundRect(x, y, w, 12, 6, ui::rgb(ui::TILE));
  if (percent > 0) lcd.fillSmoothRoundRect(x, y, std::max(12, w * percent / 100), 12, 6, ui::rgb(ui::INFO));
}

static void receiveUpdate() {
  feedLoopWatchdog();  // each raw chunk, including start, end, refusal and abort callbacks
  HTTPRaw &raw = page.raw();
  if (raw.status == RAW_START) {
    updateKey = checkKey();
    updateRefused = !canUpdate() || page.header("X-PIN") != net.pin || net.pin.isEmpty() || updateKey != KeyCheck::Ok ||
                    (lockedUntil && (int32_t)(millis() - lockedUntil) < 0);
    if (updateRefused) return;
    updating = Update.begin(UPDATE_SIZE_UNKNOWN);
    Serial.printf("#update %s\n", updating ? "started" : Update.errorString());
    if (updating) updateScreen(words::tr("Updating the panel..."), 0);
  } else if (raw.status == RAW_WRITE && updating) {
    if (Update.write(raw.buf, raw.currentSize) != raw.currentSize) updating = false, Update.abort();
    static int shown = -1;
    int percent = page.clientContentLength() ? (int)(raw.totalSize * 100 / page.clientContentLength()) : 0;
    if (percent / 5 != shown) shown = percent / 5, updateScreen(words::tr("Updating the panel..."), percent);
  } else if (raw.status == RAW_ABORTED && updating) {
    updating = false, Update.abort();
  }
  feedLoopWatchdog();
}

static void finishUpdate() {
  feedLoopWatchdog();
  if (!canUpdate()) return page.send(501, "text/plain", "This panel updates over USB only, until an update over USB gives it room");
  // Answers wrong PIN or key, too many tries, or no PIN or key, and counts the try.
  if (updateRefused) {
    if (pinOk() && keyAnswer(updateKey)) page.send(400, "text/plain", "Update refused");
    return;
  }
  bool ok = updating && Update.end(true);
  feedLoopWatchdog();  // final flash write / image validation completed
  updating = false;
  if (!ok) {
    Serial.printf("#update failed: %s\n", Update.errorString());
    page.send(500, "text/plain", String("Update failed, still on the old program: ") + Update.errorString());
    return drawAll();
  }
  Serial.println("#update done, restarting");
  updateScreen(words::tr("Updated. Restarting..."), 100);
  page.send(200, "text/plain", "Updated, restarting");
  feedLoopWatchdog();
  delay(500);
  ESP.restart();
}

static void serveSettings() {
  if (!pageStarted) {
    if (WiFi.status() != WL_CONNECTED && !rescueOpen) return;
    const char *headers[] = {"X-PIN", "X-Key"};
    page.collectHeaders(headers, 2);
    page.on("/", HTTP_GET, [] { page.send(200, "text/html", SETTINGS_PAGE); });
    page.on("/settings", HTTP_GET, [] { if (pinOk()) sendSettings(); });
    page.on("/settings", HTTP_POST, changeSettings);
    page.on("/challenge", HTTP_GET, sendChallenge);
    page.on("/wifi/scan", HTTP_GET, scanWifi);
    page.on("/wifi", HTTP_POST, changeWifi);
    page.on("/update", HTTP_POST, finishUpdate, receiveUpdate);
    page.onNotFound([] { page.send(404, "text/plain", "Not here"); });
    page.begin();
    pageStarted = true;
    Serial.println("#settings page started");
  }
  page.handleClient();
}
#endif

// A touch counts after three readings in a row on the same spot, so one noisy reading never sends anything, and the
// finger must lift before the next one. Two ways bring up the menu, on the buttons screen only:
//  - a swipe up that starts in the bottom sixth of the screen. Such a touch waits to see: if the finger lifts without
//    going up, it is a tap where it was (fingers only register a little way in from the edge, so the band is wide);
//  - a finger held on the top bar for a second.
static void readTouch() {
  static uint32_t lastRead, downAt;
  static int candidate = -2, same, released, startX, startY, lastX, lastY, readings, early, lowestY;
  static bool held, atEdge, onBar, pendingTap, swiped;
  if (millis() - lastRead < 10) return;
  lastRead = millis();

  int x, y, rawA, rawB;
  if (!touchRead(x, y, rawA, rawB)) {
    if (touchLog && held) Serial.printf("#t - %lu\n", (unsigned long)millis());
    candidate = -2, same = 0, early = 0;
    // A swipe on the resistive 2.8" screen loses the finger for a moment while it slides: that is not a lift.
    if (held && ++released >= (atEdge ? 10 : 3)) {
      held = false;
      if (!swiped && readings >= 3 && (atEdge || pendingTap)) tap(pendingTap ? startX : lastX, pendingTap ? startY : lastY);
      atEdge = onBar = pendingTap = swiped = false;
      untouch();
    }
    return;
  }
  released = 0;
  lastTouch = millis();
  toScreen(x, y);
  if (touchLog)
    Serial.printf("#t %d %d raw %d %d %lu%s%s\n", x, y, rawA, rawB, (unsigned long)millis(), held ? " held" : "",
                  atEdge ? " edge" : "");
  if (held) {
    readings++, lastX = x, lastY = y;
    int dx = x - startX, dy = y - startY;
    if (mode == Mode::Buttons && ui::pages(count()) > 1 && !swiped && abs(dx) >= ui::W / 3 && abs(dx) > abs(dy) * 3 / 2) {
      swiped = true, atEdge = pendingTap = false;
      currentPage = constrain(currentPage + (dx < 0 ? 1 : -1), 0, ui::pages(count()) - 1);
      drawAll();
    }
    if (atEdge && !swiped && startY - y >= (ui::big() ? 40 : 30) && startY - y > abs(dx) * 3 / 2)
      atEdge = false, swipeUp();
    if (onBar && millis() - downAt > 1000) onBar = false, swipeUp();
    return;
  }
  // A touch that starts near the bottom may be a swipe up to the menu. Judged on the first few readings and the
  // lowest of them, in the bottom quarter: a resistive screen (the 2.8") can read a landing finger far off at first,
  // and a finger often first registers a little way in from the edge.
  early++, lowestY = early == 1 ? y : std::max(lowestY, y);
  if (mode == Mode::Buttons && early <= 3 && y >= ui::H - ui::H / 4) {
    held = atEdge = true, pendingTap = swiped = false, startX = x, startY = lowestY, lastY = y, lastX = x, readings = 1;
    return;
  }
  int spot = mode == Mode::Buttons  ? ui::buttonAt(x, y, count(), currentPage)
           : mode == Mode::Menu     ? ui::menuAt(x, y)
           : mode == Mode::Settings ? ui::settingsAt(x, y)
           : mode == Mode::Pin      ? ui::keyAt(x, y)
           : mode == Mode::House    ? ui::houseAt(x, y)
                                    : 0;
  same = spot == candidate ? same + 1 : 1;
  candidate = spot;
  if (same < 3) return;
  held = true, downAt = millis(), startX = lastX = x, startY = lastY = y, readings = 3, swiped = pendingTap = false;
  if (mode == Mode::Buttons && y < ui::headerH()) {
#if !WIFI_FALLBACK
    // LightUsher refused the PIN the panel has: a tap on the red bar asks for the right one.
    if (!linked && (!strcmp(wifiProblem, "wrong-pin") || !strcmp(wifiProblem, "locked"))) return startPin(PinFor::House);
#endif
    onBar = true;  // a hold here opens the menu; a short touch does nothing
    return;
  }
  if (mode == Mode::Buttons && ui::pages(count()) > 1) pendingTap = true;
  else tap(x, y);
}

// On power-up only: the app's spotlight, "LightUsher", and this panel's name and version, faded in while the panel
// starts (version 23). It is on screen for about a second, never when waking from the lock screen.
static uint32_t splashAt;

static void splash() {
  lcd.setRotation(upright ? (turned ? 2 : 0) : (turned ? 3 : 1));
  ui::resize(lcd.width(), lcd.height());
  lcd.setBrightness(0);
  lcd.fillScreen(ui::rgb(0x0B0E13));
  int size = ui::big() ? SPLASH_120 : SPLASH_88;
  const uint16_t *logo = ui::big() ? SPLASH_LOGO_120 : SPLASH_LOGO_88;
  int x = (ui::W - size) / 2, y = ui::H / 2 - size / 2 - (ui::big() ? 30 : 22);
  lcd.pushImage(x, y, size, size, (const lgfx::rgb565_t *)logo);
  lcd.setFont(&ui::fTitle);
  lcd.setTextDatum(top_center);
  lcd.setTextColor(ui::rgb(ui::TEXT));
  lcd.drawString("LightUsher", ui::W / 2, y + size + (ui::big() ? 14 : 8));
  lcd.setFont(&ui::fSmall);
  lcd.setTextColor(ui::rgb(ui::MUTED));
  String line = (panelName.length() ? panelName + ", " : String("")) + "version " + VERSION;
  lcd.drawString(line.c_str(), ui::W / 2, y + size + (ui::big() ? 44 : 32));
  for (int level = 0; level <= 150; level += 10) lcd.setBrightness(level), delay(12);
  splashAt = millis();
}

// The splash fades out before the buttons come in.
static void endSplash() {
  while (millis() - splashAt < 1100) delay(10);
  for (int level = 150; level >= 0; level -= 15) lcd.setBrightness(level), delay(10);
}

void setup() {
  esp_reset_reason_t why = esp_reset_reason();
  reportRestart = why == ESP_RST_TASK_WDT ? "task-wdt" : why == ESP_RST_PANIC ? "panic" : nullptr;
  uint64_t mac = ESP.getEfuseMac();
  char id[13];
  for (int i = 0; i < 6; i++) snprintf(id + 2 * i, 3, "%02X", (unsigned)((mac >> (8 * i)) & 0xFF));
  panelId = id;
  Serial.setRxBufferSize(4096);
  Serial.begin(115200);
#if ARDUINO_USB_CDC_ON_BOOT
  Serial.setTxTimeoutMs(5);  // per driver wait, not a whole-write deadline; keep USB backpressure waits short
#endif
  boardBegin();
  ui::begin(SCREEN_W, SCREEN_H);
  Preferences prefs;
  prefs.begin("panel");
  upright = prefs.getBool("upright", false), turned = prefs.getBool("turned", false);
  pinLock = prefs.getBool("pinLock", false), lockPin = prefs.getString("lockPin", "");
  panelKey = prefs.getString("key", "");
#if !WIFI_FALLBACK
  hubAddress = prefs.getString("hub", "");
#endif
  panelName = prefs.getString("name", ""), panelAbout = prefs.getString("about", "");
  panelRole = prefs.getString("role", "house");
  lockMinutes = prefs.getUChar("lockMin", 0);
  words::spanish() = prefs.getString("lang", "en") == "es";
  if (pinLock && lockPin.length() == 4) mode = Mode::Clock;  // after a power cut too
  else pinLock = false;
  String saved = prefs.isKey("layout") ? prefs.getString("layout") : String();
  prefs.end();
  splash();
  endSplash();
  if (!saved.length() || !useLayout(saved.c_str())) useLayout(DEFAULT_LAYOUT);
#if WIFI_FALLBACK
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);
  WiFi.begin(WIFI_NAME, WIFI_PASSWORD);  // the core reconnects by itself
#else
  loadNet();
  startWifi();
  xTaskCreatePinnedToCore(wifiTask, "houselights", 8192, nullptr, 1, nullptr, 0);
#endif
  startLoopWatchdog();  // board, preferences, splash, layout and initial Wi-Fi startup have all finished
}

void loop() {
#if defined(BOARD_E32R40T)
  static uint32_t heapAt;
  if (millis() - heapAt >= 10000) {
    heapAt = millis();
    const uint32_t caps = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
    Serial.printf("#heap wifi=%d free=%u largest=%u minimum=%u\n",
                  (int)WiFi.status(), (unsigned)heap_caps_get_free_size(caps),
                  (unsigned)heap_caps_get_largest_free_block(caps),
                  (unsigned)heap_caps_get_minimum_free_size(caps));
  }
#endif
  static uint32_t lastHello;
  static ui::Link shown = ui::Link::None;
  readSerial();
  readTouch();
  reportAbout();
  if (!finding) readRoom();
  if (!finding) breathe();  // the flash of "Find this panel" stays at full brightness; drawAll() sets it back after

  if (millis() - lastHello >= 1000) {
    lastHello = millis();
    Serial.printf("HELLO:houselights-panel:%s:%s:%08lx\n", VERSION, BOARD_NAME, (unsigned long)layoutHash);
  }
  if (linked && millis() - linkAt > LINK_LOST_MS) linked = false;
#if PANEL_EAR
  ear::service();
  // Over USB the ear's lines go straight out; over Wi-Fi the Wi-Fi task posts them.
  if (linked) {
    String heard = ear::take();
    if (heard.length()) Serial.print(heard);
  }
#endif
#if !WIFI_FALLBACK
  pollWifi();
  serviceFinder();
  serviceHub();
  reportWifi();
  if (applyWifiAt && (int32_t)(millis() - applyWifiAt) >= 0) {
    applyWifiAt = 0;
    startWifi();
    if (mode == Mode::Menu) drawAll();
  }
  keepJoining();
  serveSettings();
  if (wifiLinked && millis() - wifiAt > LINK_LOST_MS) wifiLinked = false;
#endif
  if (link() != shown) shown = link(), headerDirty = true;

  for (int i = 0; i < count(); i++) {
    uint32_t age = millis() - lookAt[i];
    if (looks[i] == ui::Look::Pressed && age > ACK_TIMEOUT_MS) fail(i, words::tr("The Mac did not answer"));
    else if ((looks[i] == ui::Look::Sent && age > SENT_MS) || (looks[i] == ui::Look::Failed && age > FAILED_MS) || (looks[i] == ui::Look::Armed && age >= 3000))
      setLook(i, ui::Look::Normal);
  }
  if (!error.empty() && millis() - errorAt > FAILED_MS) error = "", headerDirty = true;
  serviceFind();
  serviceNote();
  if (headerDirty && !finding) {
    headerDirty = false;
    if (barShown()) ui::header(lcd, layout, link(), alert(), barTitle());
  }
#if PANEL_EAR
  // The sound-level bar in the top bar, about 8 times a second; it falls a step at a time so it does not flicker.
  static uint32_t meterAt;
  if (millis() - meterAt >= 125) {
    meterAt = millis();
    int heard = ear::level(), shownLevel = ui::earLevel;
    int next = heard < 0 ? -1 : max(heard, shownLevel - 1);
    if ((next < 0) != (shownLevel < 0)) ui::earLevel = next, headerDirty = true;  // the title makes room, or takes it back
    else if (next != shownLevel) {
      ui::earLevel = next;
      if (barShown() && alert().empty() && !headerDirty) ui::earMeter(lcd, link());
    }
  }
#endif
  uint32_t idle = millis() - lastTouch;
  if (mode == Mode::House && idle > HOUSE_IDLE_MS) closeHouse();
  if (mode == Mode::Pin && idle > PIN_IDLE_MS) typed = "", ui::okKey = false, show(pinLeaves());
  if (lockMinutes && mode != Mode::Clock && mode != Mode::Pin && mode != Mode::Note && idle > (uint32_t)lockMinutes * 60000) {
    Serial.println("#locked");
    show(Mode::Clock);
  }
  static int shownMinute = -2;
  if (!finding && mode == Mode::Clock && minuteOfDay() != shownMinute) shownMinute = minuteOfDay(), drawAll();
  feedLoopWatchdog();  // one complete pass: serial, touch, Wi-Fi mailboxes, web page and display
  delay(2);
}
