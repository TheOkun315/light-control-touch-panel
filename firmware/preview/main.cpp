// Draws the panel's real screens (include/ui.h) into picture files on the Mac. See render.sh.
#define LGFX_USE_V1
#include <cassert>
#include <LovyanGFX.hpp>
#include <string>

#include "../include/default_layout.h"
#include "../include/ui.h"

static void save(lgfx::LGFX_Sprite &s, const std::string &path) {
  FILE *f = fopen(path.c_str(), "wb");
  fprintf(f, "P6\n%d %d\n255\n", ui::W, ui::H);
  for (int y = 0; y < ui::H; y++)
    for (int x = 0; x < ui::W; x++) {
      auto c = s.readPixelRGB(x, y);
      fputc(c.R8(), f), fputc(c.G8(), f), fputc(c.B8(), f);
    }
  fclose(f);
}

int main(int argc, char **argv) {  // preview <folder> <width> <height> [layout file [all]]
  ui::begin(atoi(argv[2]), atoi(argv[3]));
  // PANEL_LANG=es draws the Spanish screens (version 37).
  const char *lang = getenv("PANEL_LANG");
  words::spanish() = lang && !strcmp(lang, "es");
  using words::tr;
  std::string dir = std::string(argv[1]) + "/" + argv[2] + "x" + argv[3] + "-", text = DEFAULT_LAYOUT;
  if (argc > 4) {
    FILE *f = fopen(argv[4], "rb");
    char buf[4000];
    text.assign(buf, fread(buf, 1, sizeof buf, f));
    fclose(f);
  }
  Layout all;
  if (!all.parse(text)) return puts("bad layout"), 1;
  lgfx::LGFX_Sprite s;
  s.setColorDepth(16);
  s.createSprite(ui::W, ui::H);
  ui::Look looks[Layout::MAX_BUTTONS] = {};
  bool lit[Layout::MAX_BUTTONS] = {};
  auto index = [&](const char *id) {
    for (size_t i = 0; i < all.buttons.size(); i++)
      if (all.buttons[i].id == id) return (int)i;
    return 0;
  };
  auto shot = [&](const char *name, ui::Link link, const char *alert) {
    ui::screen(s, all, link, alert, looks, lit);
    save(s, dir + name + ".ppm");
  };
  shot("1-ready", ui::Link::Ready, "");
  looks[0] = ui::Look::Armed, shot("1-armed", ui::Link::Ready, "");
  looks[0] = ui::Look::Normal;
  if (argc == 5) return 0;  // with "all" after the layout file, every screen uses that layout
  ui::Info info{"37", "es3c40p", tr("Connected by USB"), "Wi-Fi: Church, 192.168.1.40", "Sound booth", "Dec 22",
                ui::H > ui::W, false, true, 5};
  ui::screen(s, all, ui::Link::Ready, "", looks, lit), ui::menu(s, info), save(s, dir + "8-menu.ppm");
  ui::settings(s, info), save(s, dir + "9-settings.ppm");
  ui::pinPad(s, tr("Enter the PIN"), 2, ""), save(s, dir + "a-pin.ppm");
  ui::pinPad(s, tr("Enter the PIN"), 0, tr("Wrong PIN")), save(s, dir + "b-pin-wrong.ppm");
  ui::pinPad(s, tr("Choose a 4-digit PIN"), 0, tr("Too easy to guess. Try another")), save(s, dir + "b-pin-choose.ppm");
  ui::pinPad(s, tr("LightUsher web remote PIN"), 0, tr("Too many wrong PINs. Wait a minute")), save(s, dir + "b-pin-house.ppm");
  ui::pinPad(s, tr("Enter it again"), 1, tr("They did not match. Try again")), save(s, dir + "b-pin-again.ppm");
  // The Mac's address by hand (program 49): begun, and whole. The middle of every key is that key.
  ui::addressKeys = true;
  ui::addressPad(s, tr("The Mac's IP"), "192.168.1."), save(s, dir + "b-mac.ppm");
  for (int k = ui::KEY_0; k <= ui::KEY_DONE; k++) {
    ui::Rect r = k == ui::KEY_DONE ? ui::spot(ui::SET_DONE) : ui::keyRect(k);
    assert(ui::keyAt(r.x + r.w / 2, r.y + r.h / 2) == k);
  }
  ui::okKey = true, ui::addressPad(s, tr("The Mac's IP"), "192.168.178.203"), save(s, dir + "b-mac-whole.ppm");
  ui::okKey = ui::addressKeys = false;
  for (int k = ui::MENU_SETTINGS; k <= ui::MENU_CLOSE; k++) {
    ui::Rect r = ui::spot(k);
    assert(ui::menuAt(r.x + r.w / 2, r.y + r.h / 2) == k && r.x + r.w < ui::W && r.y + r.h < ui::H);
  }
  if (words::spanish())
    ui::clock(s, "10:47", "Miércoles 24 de diciembre", "Mié 24 dic", all.title, "En uso: Worship", tr("Touch to unlock"));
  else
    ui::clock(s, "10:47", "Wednesday 24 December", "Wed 24 Dec", all.title, "Worship is on", tr("Touch to unlock"));
  save(s, dir + "c-clock.ppm");
  // Colour strips from LightUsher (version 8).
  const std::vector<std::pair<uint32_t, int>> strips[] = {
      {}, {{0x0000ff, 60}, {0xffd6a0, 40}}, {{0xffd6a0, 100}}, {{0xff0000, 50}, {0xffc5e0, 30}, {0xffd6a0, 20}}};
  for (size_t i = 0; i < all.buttons.size(); i++)
    if (!all.buttons[i].send.empty()) all.buttons[i].hasStrip = true, all.buttons[i].strip = strips[i % 4];
  for (auto &l : lit) l = false;
  for (auto &l : looks) l = ui::Look::Normal;
  lit[index("worship")] = true;
  ui::screen(s, all, ui::Link::Ready, "", looks, lit), save(s, dir + "d-strips.ppm");
  int worship = index("worship"), house = index("house_50"), blackout = index("blackout"), sermon = index("sermon");
  lit[house] = lit[worship] = true;
  shot("2-lit", ui::Link::Ready, "");
  looks[sermon] = ui::Look::Pressed, shot("3-pressed", ui::Link::Ready, "");
  looks[sermon] = ui::Look::Sent, lit[worship] = false, lit[sermon] = true, shot("4-sent", ui::Link::Ready, "");
  looks[sermon] = ui::Look::Normal, lit[blackout] = true, shot("5-blackout", ui::Link::Ready, words::spanish() ? "En uso: Blackout" : "Blackout is on");
  lit[blackout] = lit[sermon] = lit[house] = false;
  looks[worship] = ui::Look::Failed, shot("6-not-sent", ui::Link::None, tr("No connection to the Mac"));
  looks[worship] = ui::Look::Normal, shot("7-not-listening", ui::Link::NotListening, "");
  // Blackout and Panic on (program 44): the two ends of their red breath.
  {
    for (auto &l : lit) l = false;
    lit[index("@blackout")] = lit[index("@panic")] = true;
    ui::breath = 0, shot("g-on-breath-in", ui::Link::Ready, words::spanish() ? "En uso: Pánico" : "Panic is on");
    ui::breath = 100, shot("g-on-breath-out", ui::Link::Ready, words::spanish() ? "En uso: Pánico" : "Panic is on");
    for (auto &l : lit) l = false;
  }
  // The house lights' tile and its sheet of levels (program 46).
  {
    Layout with = all;
    Button &tile = with.buttons[index("house_50")];
    tile.id = "@house", tile.label = words::spanish() ? "Luces de la sala" : "House lights", tile.group = "", tile.send = tile.sendOff = "";
    tile.color = 0xFFD28A;
    for (int level : {0, 100, 50}) {
      tile.level = level, ui::houseStrip(tile);
      ui::screen(s, with, ui::Link::Ready, "", looks, lit);
      save(s, dir + "h-house-" + std::to_string(level) + ".ppm");
    }
    // The middle of every button is that button, whatever the screen's size and direction, and above the sheet closes it.
    for (int k = 0; k < 5; k++) {
      ui::Rect r = ui::houseRect(k);
      assert(ui::houseAt(r.x + r.w / 2, r.y + r.h / 2) == ui::HOUSE_LEVEL + k && r.x + r.w < ui::W && r.y + r.h < ui::H);
    }
    assert(ui::houseAt(ui::W / 2, ui::H - ui::houseSheetH() - 1) == ui::HOUSE_CLOSE);
    ui::houseSheet(s, tile, -1), save(s, dir + "i-house-sheet.ppm");
    // Drawn over itself, as while it is open: a level just tapped, then a narrower number, then one between the steps.
    ui::houseSheet(s, tile, 25, false), save(s, dir + "i-house-asked.ppm");
    tile.level = 5, ui::houseSheet(s, tile, -1, false), save(s, dir + "i-house-between.ppm");
    // A hallway panel with few buttons, where the tiles are larger.
    Layout few = with;
    few.buttons.insert(few.buttons.begin() + 2, tile);
    for (int n : {9, 7, 6, 5, 4, 3}) {
      few.buttons.resize(n), few.buttons[2].level = 100, ui::houseStrip(few.buttons[2]);
      ui::screen(s, few, ui::Link::Ready, "", looks, lit), save(s, dir + "j-house-of-" + std::to_string(n) + ".ppm");
    }
    // Beside it the stage's and a group's (program 52), each with its own level.
    Layout three = with;
    int at = index("house_50");
    three.buttons.insert(three.buttons.begin() + at + 1, 2, tile);
    Button &stage = three.buttons[at + 1], &speaker = three.buttons[at + 2];
    stage.id = "@stage", stage.label = words::spanish() ? "Luces del escenario" : "Stage lights", stage.color = 0x8FE0C8, stage.level = 100;
    speaker.id = "@f.0a1b2c3d", speaker.label = words::spanish() ? "Orador" : "Speaker", speaker.color = 0xC8B6FF, speaker.level = 75;
    three.buttons[at].level = 25;
    for (int k = 0; k < 3; k++) ui::houseStrip(three.buttons[at + k]);
    ui::screen(s, three, ui::Link::Ready, "", looks, lit), save(s, dir + "h-faders.ppm");
    ui::houseSheet(s, stage, 50), save(s, dir + "i-fader-sheet.ppm");
  }
  // A message from the booth (program 47): short, usual, the longest there can be, and one with a very long word.
  {
    const char *texts[] = {"Come to the booth", "Parent needed in the nursery, please",
                           "Lucía's mother is needed in the nursery on the second floor as soon as the song ends; please use the side door. Thanks.",
                           "Schlechtwettermaßnahmen_im_Außenbereich"};
    assert(strlen(texts[2]) >= 119);
    for (int i = 0; i < 4; i++) ui::note(s, texts[i], i % 2 == 0), save(s, dir + "k-message-" + std::to_string(i) + ".ppm");
    ui::noteFrame(s, true), save(s, dir + "k-message-flash.ppm");
  }
  // A booth panel with GO (program 41): the next cue and its note in the top bar, in place of the show's name.
  ui::screen(s, all, ui::Link::Ready, "", looks, lit, 0,
             std::string(tr("Next:")) + (words::spanish() ? " Sermón - cuando el pastor se pone de pie" : " Sermon - when the pastor stands"));
  save(s, dir + "e-next-cue.ppm");
  // The 4" panel's microphone as Follow's ear: the sound-level bar beside the Ready dot (the long title makes room).
  ui::earLevel = 3, shot("f-listening", ui::Link::Ready, "");
  ui::earLevel = 5;
  ui::screen(s, all, ui::Link::Wifi, "", looks, lit, 0,
             std::string(tr("Next:")) + (words::spanish() ? " Sermón - cuando el pastor se pone de pie" : " Sermon - when the pastor stands"));
  save(s, dir + "f-listening-loud.ppm");
  ui::earLevel = -1;
}
