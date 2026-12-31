// Everything that is drawn, for both screen sizes. Draws into any LovyanGFX target, so preview/ renders the same code
// on a Mac. Each piece is drawn off screen, so nothing flickers.
#pragma once
#include <LovyanGFX.hpp>
#include <algorithm>

#include "layout.h"
#include "words.h"

namespace ui {

enum class Link { None, NotListening, Ready, Wifi, Hub };
enum class Look { Normal, Pressed, Sent, Failed, Armed };

struct Rect {
  int x, y, w, h;
};

static const uint32_t BACK = 0x111317, TILE = 0x23262C, EDGE = 0x3B414B, TEXT = 0xE8ECF2, MUTED = 0xA4ADBA,
                      GOOD = 0x35D07F, WARN = 0xFFB84D, BAD = 0xFF5148, INFO = 0x4DA3FF;

static int W = 320, H = 240;
// How far Blackout and Panic are through their breath while on, 0 (their usual lit look) to 100 (all red): main.cpp
// moves it about every 2.4 seconds and redraws just those two buttons (program 44).
static int breath = 100;
static bool large;  // the 4" screen, in either direction
static bool big() { return large; }
static bool upright() { return H > W; }  // turned 90 degrees, for a wall
static int headerH() { return big() ? 44 : 32; }
static int gap() { return big() ? 8 : 6; }
static int pageSize() { return 12; }
static int pages(int count) { return (count + pageSize() - 1) / pageSize(); }
static int pageCount(int count, int page) { return std::min(pageSize(), count - page * pageSize()); }
static int pageFooterH(int count) { return pages(count) > 1 ? (big() ? 22 : 16) : 0; }

static lgfx::VLWfont fTitle, fLabel, fSmall, fTiny, fIcons, fIconsSmall;  // fTitle is also the middle size for names on the 4" screen

// After a turn of the screen: the same fonts, other sizes.
static void resize(int w, int h) { W = w, H = h; }

static void begin(int w, int h) {
  W = w, H = h;
  large = std::max(w, h) >= 480;
  static lgfx::PointerWrapper data[6];
  auto load = [](lgfx::VLWfont &font, lgfx::PointerWrapper &d, const uint8_t *bytes, size_t n) {
    d.set(bytes, n);
    font.loadFont(&d);
  };
  if (big()) {
    load(fTitle, data[0], TEXT_19, sizeof TEXT_19);
    load(fLabel, data[1], TEXT_21, sizeof TEXT_21);
    load(fSmall, data[2], TEXT_17, sizeof TEXT_17);
    load(fIcons, data[3], ICONS_48, sizeof ICONS_48);
    load(fIconsSmall, data[4], ICONS_28, sizeof ICONS_28);
    load(fTiny, data[5], TEXT_15, sizeof TEXT_15);  // a long word on a button (Spanish menu); not loaded, it crashed
  } else {
    load(fTitle, data[0], TEXT_15, sizeof TEXT_15);
    load(fLabel, data[1], TEXT_19, sizeof TEXT_19);
    load(fSmall, data[2], TEXT_16, sizeof TEXT_16);
    load(fIcons, data[3], ICONS_28, sizeof ICONS_28);
    load(fTiny, data[4], TEXT_13, sizeof TEXT_13);
  }
}

// ---------------------------------------------------------------- where things are

static int columns(int count) {
  if (upright()) return count <= 4 ? 1 : count <= 8 ? 2 : 3;
  if (big()) return count <= 4 ? 2 : count <= 6 ? 3 : 4;
  return count <= 8 ? 2 : count <= 9 ? 3 : 4;  // 10 to 12: the same grid as the 4" screen
}

static Rect buttonRect(int i, int count, bool paged = false) {
  int cols = columns(count), rows = (count + cols - 1) / cols, g = gap();
  int w = (W - g * (cols + 1)) / cols, h = (H - headerH() - (paged ? pageFooterH(pageSize() + 1) : 0) - g * rows) / rows;
  int left = (W - cols * w - (cols - 1) * g) / 2;
  return {left + (i % cols) * (w + g), headerH() + (i / cols) * (h + g), w, h};
}

// Half of the gap around a button counts as the button.
static int buttonAt(int x, int y, int count, int page = 0) {
  int g = gap() / 2;
  int visible = pageCount(count, page);
  for (int i = 0; i < visible; i++) {
    Rect r = buttonRect(i, visible, pages(count) > 1);
    if (x >= r.x - g && x < r.x + r.w + g && y >= r.y - g && y < r.y + r.h + g) return page * pageSize() + i;
  }
  return -1;
}

// ---------------------------------------------------------------- drawing

static uint32_t mix(uint32_t a, uint32_t b, int percentB) {
  uint32_t out = 0;
  for (int s = 0; s <= 16; s += 8) {
    int ca = (a >> s) & 255, cb = (b >> s) & 255;
    out |= (uint32_t)(ca + (cb - ca) * percentB / 100) << s;
  }
  return out;
}

static int luminance(uint32_t c) { return (((c >> 16) & 255) * 30 + ((c >> 8) & 255) * 59 + (c & 255) * 11) / 100; }

static uint16_t rgb(uint32_t c) { return lgfx::color565(c >> 16, c >> 8, c); }

// Every piece of the screen (a button, the top bar, the menu, the clock...) is drawn off screen and pushed whole. The buffer goes in the board's
// extra memory (PSRAM) when it has some. The others have only the chip's own, which Wi-Fi, the settings page and a few new button sets in a row leave
// broken up: a buffer that could not be had used to leave the buttons black after unlocking (21 Dec, version 30). So there a large piece is drawn in
// strips, one below the other, from a buffer that is as small as it has to be: the same picture, for the same painter only moves up.
#ifndef STRIP_BYTES
#if defined(BOARD_E32R40T)
#define STRIP_BYTES 24576  // 480 pixels across, and no extra memory
#else
#define STRIP_BYTES 0x7fffffff  // all of it, while there is room
#endif
#endif
template <class Paint>
static void region(lgfx::LovyanGFX &screen, const Rect &r, Paint paint) {
  if (r.w <= 0 || r.h <= 0) return;
  lgfx::LGFX_Sprite strip(&screen);
  strip.setColorDepth(16);
#if defined(BOARD_HAS_PSRAM)
  strip.setPsram(true);
#endif
  int rows = std::max(1, std::min<int>(r.h, STRIP_BYTES / (r.w * 2)));
  while (rows && !strip.createSprite(r.w, rows)) rows /= 2;
  int32_t cx, cy, cw, ch;
  screen.getClipRect(&cx, &cy, &cw, &ch);
  int left = std::max<int>(cx, r.x), top = std::max<int>(cy, r.y);
  int right = std::min<int>(cx + cw, r.x + r.w), bottom = std::min<int>(cy + ch, r.y + r.h);
  screen.setClipRect(left, top, std::max(0, right - left), std::max(0, bottom - top));
  if (!rows) {  // not even one line: plainly, straight on the screen
    screen.setTextSize(1);
    paint(screen, r.x, r.y);
    screen.setTextSize(1);
  }
  for (int y = 0; rows && y < r.h; y += rows) {
    strip.setTextSize(1);
    paint(strip, 0, -y);
    strip.pushSprite(r.x, r.y + y);
  }
  screen.setClipRect(cx, cy, cw, ch);
}

// `behind`: the colour around the tile, which shows at its round corners.
static void tile(lgfx::LovyanGFX &g, int ox, int oy, int w, int h, uint32_t fill, uint32_t edge, int border, uint32_t behind = BACK) {
  int r = big() ? 14 : 10;
  g.fillRect(ox, oy, w, h, rgb(behind));
  g.fillSmoothRoundRect(ox, oy, w, h, r, rgb(edge));
  g.fillSmoothRoundRect(ox + border, oy + border, w - 2 * border, h - 2 * border, r - border, rgb(fill));
  // A narrow highlight gives the face a little depth without another buffer or gradient pass.
  g.drawFastHLine(ox + r, oy + border + 1, std::max(0, w - 2 * r), rgb(mix(fill, 0xFFFFFF, 12)));
}

static void glyph(lgfx::LovyanGFX &g, uint16_t code, int cx, int cy, uint32_t color, const lgfx::VLWfont &font = fIcons) {
  if (!code) return;
  char utf8[4] = {(char)(0xE0 | code >> 12), (char)(0x80 | ((code >> 6) & 63)), (char)(0x80 | (code & 63)), 0};
  g.setFont(&font);
  g.setTextColor(rgb(color));
  g.setTextDatum(middle_center);
  g.drawString(utf8, cx, cy);
}

static std::string fitted(lgfx::LovyanGFX &g, std::string s, int width) {
  if (g.textWidth(s.c_str()) <= width) return s;
  while (!s.empty() && g.textWidth((s + "...").c_str()) > width) {
    while (!s.empty() && (s.back() & 0xC0) == 0x80) s.pop_back();  // whole UTF-8 letters
    if (!s.empty()) s.pop_back();
  }
  return s + "...";
}

// The name area of a tile: to the right of the icon on a wide tile, under it on a tall one.
static bool tall(const Rect &r) { return r.h > 80; }
static bool compact(const Rect &r) { return !big() && r.w < 80; }  // 4 across on the 2.8" screen: icon on top, tiny name
static int iconBox(const Rect &r) { return r.w > 120 ? 40 : 0; }
static int labelWidth(const Rect &r) { return compact(r) ? r.w - 2 : tall(r) ? r.w - 8 : iconBox(r) ? r.w - iconBox(r) - 12 : r.w - 20; }

// The largest font in which every name fits on one line, so all tiles look alike; else the smallest.
static const lgfx::VLWfont *labelFont(lgfx::LovyanGFX &g, const Layout &all, int page) {
  int visible = pageCount(all.buttons.size(), page);
  Rect r = buttonRect(0, visible, pages(all.buttons.size()) > 1);
  if (compact(r)) return &fTiny;
  int width = labelWidth(r);
  for (const lgfx::VLWfont *font : {&fLabel, big() ? &fTitle : &fSmall, &fSmall}) {
    g.setFont(font);
    bool fits = true;
    for (int i = page * pageSize(); i < page * pageSize() + visible; i++)
      fits = fits && g.textWidth(all.buttons[i].label.c_str()) <= width;
    if (fits) return font;
  }
  return &fSmall;
}

// One line if it fits, else two lines split at the best space; what is still too long is cut.
static void label(lgfx::LovyanGFX &g, const std::string &s, int x, int cy, int width, uint32_t color,
                  int line = big() ? 11 : 9) {
  g.setTextColor(rgb(color));
  if (g.textWidth(s.c_str()) <= width) return (void)g.drawString(s.c_str(), x, cy);
  int best = 9999;
  size_t split = 0;
  for (size_t p = s.find(' '); p != std::string::npos; p = s.find(' ', p + 1)) {
    int widest = std::max(g.textWidth(s.substr(0, p).c_str()), g.textWidth(s.substr(p + 1).c_str()));
    if (widest < best) best = widest, split = p;
  }
  if (!split) return (void)g.drawString(fitted(g, s, width).c_str(), x, cy);
  g.drawString(fitted(g, s.substr(0, split), width).c_str(), x, cy - line);
  g.drawString(fitted(g, s.substr(split + 1), width).c_str(), x, cy + line);
}

// `lit`: the last one pressed in its group, or an on/off button that is on.
static void button(lgfx::LovyanGFX &screen, const Layout &all, int i, Look look, bool lit, int page = 0) {
  const Button &b = all.buttons[i];
  Rect r = buttonRect(i - page * pageSize(), pageCount(all.buttons.size(), page), pages(all.buttons.size()) > 1);
  region(screen, r, [&](lgfx::LovyanGFX &g, int ox, int oy) {

  uint32_t accent = b.color, ink = TEXT, iconInk = accent;
  uint16_t icon = b.icon;
  std::string text = b.label;
  if (look == Look::Failed) {
    tile(g, ox, oy, r.w, r.h, mix(TILE, BAD, 16), BAD, 2);
    ink = TEXT, iconInk = mix(BAD, 0xFFFFFF, 25), icon = ICON_WARNING, text = words::tr("Not sent");
  } else if (look == Look::Armed) {
    tile(g, ox, oy, r.w, r.h, mix(TILE, WARN, 12), WARN, 2);
    iconInk = WARN;
  } else if (look == Look::Pressed) {
    tile(g, ox, oy, r.w, r.h, mix(TILE, accent, 50), accent, 2);
    iconInk = ink = 0xFFFFFF;
  } else if (lit && (b.id == "@blackout" || b.id == "@panic")) {
    // Blackout and Panic breathe between a faint red and all red while they are on, to be seen across a room.
    ink = iconInk = 0xFFFFFF;
    tile(g, ox, oy, r.w, r.h, mix(TILE, BAD, 18 + breath * 82 / 100), BAD, 2);
    text = words::tr("Tap to undo");  // Blackout ends; Panic fades the lights back to the look before it
  } else if (lit) {
    // Keep the label readable while the scene colour marks the active perimeter.
    ink = TEXT, iconInk = mix(accent, 0xFFFFFF, 35);
    tile(g, ox, oy, r.w, r.h, mix(TILE, accent, 25), mix(accent, 0xFFFFFF, 25), 2);
    if (b.toggle() || b.id == "@blackout") text = words::tr("Tap to undo");
  } else {
    tile(g, ox, oy, r.w, r.h, TILE, EDGE, 1);
  }
  if (look == Look::Sent) icon = ICON_CHECK, iconInk = lit ? ink : GOOD;
  // The colours the scene puts on stage, along the bottom edge (from LightUsher, version 8).
  int stripH = b.hasStrip && look != Look::Failed ? 4 : 0;
  if (stripH) {
    int x = big() ? 12 : 8, w = r.w - 2 * x, y = r.h - stripH - (big() ? 6 : 5), total = 0;
    g.fillSmoothRoundRect(ox + (x), oy + (y), w, stripH, stripH / 2, rgb(mix(BACK, 0, 30)));
    for (auto &part : b.strip) total += part.second;
    for (size_t k = 0, at = x; k < b.strip.size() && total > 0; k++) {
      int pw = k + 1 == b.strip.size() ? x + w - (int)at : std::max(3, w * b.strip[k].second / total);
      g.fillRect(ox + (at), oy + (y), std::max(1, pw - 1), stripH, rgb(b.strip[k].first));
      at += pw;
    }
  }

  if (look == Look::Armed) {
    g.setFont(&fSmall);
    if (g.textWidth(b.label.c_str()) <= r.w - 12 && g.textWidth(words::tr("Tap again")) <= r.w - 12) {
      // The name and "Tap again" on two lines, where both fit whole.
      g.setTextDatum(middle_center);
      g.setTextColor(rgb(TEXT));
      g.drawString(b.label.c_str(), ox + (r.w / 2), oy + (r.h / 2 - 10));
      g.setTextColor(rgb(WARN));
      g.drawString(words::tr("Tap again"), ox + (r.w / 2), oy + (r.h / 2 + 12));
      return;
    }
    // Smaller tiles: the button's own icon says which it is, and "Tap again" takes the label's place (wrapping if
    // need be) rather than two cut-off lines.
    text = words::tr("Tap again"), ink = WARN;
  }

  // The tile of the house lights or a fader says how far up they are: where the icon is, or after the name on a low, wide tile.
  std::string level;
  if (b.hasLevels() && b.level >= 0 && look != Look::Failed) level = std::to_string(b.level) + "%";
  auto mark = [&](int x, int y, const lgfx::VLWfont &icons, const lgfx::VLWfont &digits) {
    if (level.empty() || look == Look::Sent) return glyph(g, icon, ox + (x), oy + (y), iconInk, icons);
    g.setFont(&digits);
    g.setTextDatum(middle_center);
    g.setTextColor(rgb(iconInk));
    g.drawString(level.c_str(), ox + (x), oy + (y));
  };
  const lgfx::VLWfont *font = labelFont(g, all, page);
  int h = r.h - (stripH ? stripH + (big() ? 6 : 4) : 0);  // the height above the strip
  if (compact(r)) {
    mark(r.w / 2, stripH ? 14 : 17, fIcons, fTitle);
    g.setFont(font);
    g.setTextDatum(middle_center);
    label(g, text, ox + (r.w / 2), oy + (icon ? (stripH ? 38 : 46) : h / 2), labelWidth(r), ink, 7);
  } else if (tall(r)) {
    // Allow for two label lines and the colour strip before using the 48-pixel icons.
    // The 4" portrait grid has 101-pixel tiles: the large icons collide with its labels.
    bool roomy = h >= 120;
    mark(r.w / 2, h * (roomy ? 34 : 27) / 100, big() && !roomy ? fIconsSmall : fIcons, fLabel);
    g.setFont(font);
    g.setTextDatum(middle_center);
    label(g, text, ox + (r.w / 2), oy + (icon ? h * (roomy ? 78 : 72) / 100 : h / 2), labelWidth(r), ink);
  } else {
    int box = iconBox(r);
    if (box) glyph(g, icon, ox + (6 + box / 2), oy + (h / 2 + (stripH ? 2 : 0)), iconInk);
    else g.fillSmoothRoundRect(ox + (5), oy + (h / 4), 3, h / 2, 1, rgb(iconInk));  // no room for the icon: its color as a bar
    g.setFont(font);
    if (!level.empty() && box) {  // no room for the icon, none for the number: the strip shows it
      if (g.textWidth((text + " 100%").c_str()) > labelWidth(r)) g.setFont(&fSmall);
      text += " " + level;
    }
    g.setTextDatum(box ? middle_left : middle_center);
    label(g, text, ox + (box ? box + 8 : r.w / 2 + 4), oy + (h / 2 + (stripH ? 2 : 0)), labelWidth(r), ink);
  }
  });
}

// The sound-level bar in the top bar while the 4" panel's microphone is Follow's ear: EAR_STEPS small
// segments just left of the Ready dot, lit from the left as the band gets louder, the last one amber near the top.
// -1, the default: not listening, so nothing is drawn and the bar is exactly as before. Set by main.cpp a few times a
// second; earMeter() redraws only the meter's own few pixels, so the touch loop does not wait on a whole bar.
static const int EAR_STEPS = 5;
static int earLevel = -1;
static int earSeg() { return big() ? 5 : 4; }
static int earW() { return EAR_STEPS * earSeg() + (EAR_STEPS - 1) * 2; }
static int earH() { return big() ? 14 : 10; }

static const char *linkText(Link link) {
  return link == Link::Ready ? words::tr("Ready") : link == Link::Wifi ? "Wi-Fi" : link == Link::Hub ? "Hub"
       : link == Link::NotListening ? words::tr("Not listening") : words::tr("Offline");
}

// The meter's left edge: a dot's width and a little air left of the status dot. `g` has the bar's font set.
static int earX(lgfx::LovyanGFX &g, Link link) {
  int pad = big() ? 14 : 10, dotX = W - pad - g.textWidth(linkText(link)) - (big() ? 14 : 11);
  return dotX - (big() ? 4 : 3) - (big() ? 10 : 8) - earW();
}

static void earSegments(lgfx::LovyanGFX &g, int x, int y) {
  for (int i = 0; i < EAR_STEPS; i++) {
    uint32_t c = i >= earLevel ? EDGE : i == EAR_STEPS - 1 ? WARN : GOOD;
    g.fillSmoothRoundRect(x + i * (earSeg() + 2), y, earSeg(), earH(), 1, rgb(c));
  }
}

// `alert` (a problem, or "Blackout is on") turns the whole bar red.
// `title`: what the left of the bar says in place of the show's name (the next cue on a panel with GO), if not empty.
static void header(lgfx::LovyanGFX &screen, const Layout &all, Link link, const std::string &alert,
                   const std::string &title = "") {
  int h = headerH() - 2, cy = h / 2, pad = big() ? 14 : 10;
  region(screen, {0, 0, W, h}, [&](lgfx::LovyanGFX &g, int ox, int oy) {
  g.fillRect(ox + (0), oy + (0), W, h, rgb(BACK));
  g.setFont(&fTitle);
  if (!alert.empty()) {
    g.fillSmoothRoundRect(ox + (gap()), oy + (3), W - 2 * gap(), h - 6, 8, rgb(mix(BACK, BAD, 62)));
    g.setTextColor(0xFFFFFFU);
    g.setTextDatum(middle_center);
    g.drawString(fitted(g, alert, W - 4 * gap()).c_str(), ox + (W / 2), oy + (cy));
  } else {
    const char *text = linkText(link);
    uint32_t dot = link == Link::Ready ? GOOD : link == Link::Wifi || link == Link::Hub ? INFO : link == Link::NotListening ? WARN : BAD;
    g.setTextColor(rgb(MUTED));
    g.setTextDatum(middle_right);
    g.drawString(text, ox + (W - pad), oy + (cy));
    int tw = g.textWidth(text);
    g.fillSmoothCircle(ox + (W - pad - tw - (big() ? 14 : 11)), oy + (cy), big() ? 4 : 3, rgb(dot));
    int meter = earLevel >= 0 ? earW() + (big() ? 12 : 10) : 0;
    if (earLevel >= 0) earSegments(g, ox + (earX(g, link)), oy + (cy - earH() / 2));
    g.setTextColor(rgb(TEXT));
    g.setTextDatum(middle_left);
    g.drawString(fitted(g, title.empty() ? all.title : title, W - tw - 3 * pad - 20 - meter).c_str(), ox + (pad), oy + (cy));
  }

  });
}

// Only the meter, at `earLevel`, over the bar header() last drew (no alert, same `link`).
static void earMeter(lgfx::LovyanGFX &screen, Link link) {
  if (earLevel < 0) return;
  screen.setFont(&fTitle);
  int x = earX(screen, link);
  region(screen, {x, (headerH() - 2) / 2 - earH() / 2, earW(), earH()}, [&](lgfx::LovyanGFX &g, int ox, int oy) {
  g.fillRect(ox + (0), oy + (0), earW(), earH(), rgb(BACK));
  earSegments(g, ox + (0), oy + (0));

  });
}

static void screen(lgfx::LovyanGFX &g, const Layout &all, Link link, const std::string &alert, const Look *looks,
                   const bool *lit, int page = 0, const std::string &title = "") {
  g.fillScreen(rgb(BACK));
  header(g, all, link, alert, title);
  int start = page * pageSize(), end = start + pageCount(all.buttons.size(), page);
  for (int i = start; i < end; i++) button(g, all, i, looks[i], lit[i], page);
  if (pages(all.buttons.size()) > 1) {
    int n = pages(all.buttons.size()), step = big() ? 16 : 13, y = H - pageFooterH(all.buttons.size()) / 2;
    for (int i = 0; i < n; i++) {
      int x = W / 2 + (2 * i - n + 1) * step / 2;
      if (i == page) g.fillSmoothCircle(x, y, big() ? 4 : 3, rgb(WARN));
      else g.fillSmoothCircle(x, y, big() ? 3 : 2, rgb(MUTED));
    }
  }
}

// ---------------------------------------------------------------- menu, settings, lock

// What the menu and the settings screen tell about the panel.
struct Info {
  std::string version, board, connection, wifi;
  std::string name, built;  // name: this panel's own, or "" ; built: "Dec 21"
  bool upright, turned, pinLock;
  int lockMinutes;  // 0: never
};

// The places that can be tapped on the menu, the settings and the PIN pad.
enum Spot {
  NOWHERE = -1,
  MENU_SETTINGS, MENU_LOCK, MENU_PIN, MENU_MAC, MENU_CLOSE,
  SET_DONE, SET_WIDE, SET_UPRIGHT, SET_NORMAL, SET_TURNED, SET_PIN_OFF, SET_PIN_ON, SET_SOONER, SET_LATER,
  KEY_0 = 100, KEY_9 = 109, KEY_BACK, KEY_CANCEL, KEY_DONE,
  HOUSE_LEVEL = 200, HOUSE_CLOSE = 205,
};

static int pad() { return big() ? 16 : 10; }
// The menu's five buttons: in one row, or in two or three on a narrower screen.
static int menuAcross() { return W >= 400 ? 5 : W >= 300 ? 3 : 2; }
static int menuRows() { return (5 + menuAcross() - 1) / menuAcross(); }
static int sheetH() { return (big() ? 176 : 132) + (menuRows() - 1) * (big() ? 72 : 54); }

static Rect spot(int s) {
  int p = pad(), g = gap();
  if (s >= MENU_SETTINGS && s <= MENU_CLOSE) {
    int across = menuAcross(), index = s - MENU_SETTINGS, rows = menuRows();
    int h = big() ? 64 : 48, w = (W - 2 * p - (across - 1) * g) / across;
    int top = H - p - rows * h - (rows - 1) * g;
    int left = p + (index % across) * (w + g);
    return {left, top + (index / across) * (h + g), s == MENU_CLOSE ? W - p - left : w, h};  // Close: the rest of its row
  }
  if (s == SET_DONE) {
    int w = big() ? 112 : 84;
    return {W - p - w, 5, w, headerH() - 10};
  }
  // Four rows of two choices. Wide: the name on the left. Upright: the name above.
  int row = (s - SET_WIDE) / 2, right = (s - SET_WIDE) % 2;
  if (!upright()) {
    int rowH = big() ? 54 : 40, nameW = W * 34 / 100, half = (W - nameW - p - g) / 2;
    return {nameW + right * (half + g), headerH() + g + row * (rowH + g), half, rowH};
  }
  int nameH = big() ? 26 : 20, rowH = big() ? 54 : 40, half = (W - 2 * p - g) / 2;
  return {p + right * (half + g), headerH() + p / 2 + row * (nameH + rowH + p) + nameH, half, rowH};
}

static bool inside(const Rect &r, int x, int y, int around = 0) {
  return x >= r.x - around && x < r.x + r.w + around && y >= r.y - around && y < r.y + r.h + around;
}

// A tap above the menu closes it, like the Close button.
static int menuAt(int x, int y) {
  for (int s = MENU_SETTINGS; s <= MENU_CLOSE; s++)
    if (inside(spot(s), x, y, gap() / 2)) return s;
  return y < H - sheetH() ? MENU_CLOSE : NOWHERE;
}

static int settingsAt(int x, int y) {
  for (int s = SET_DONE; s <= SET_LATER; s++)
    if (inside(spot(s), x, y, gap() / 2)) return s;
  return NOWHERE;
}

// A button of the menu, the settings or the PIN pad, drawn at r on any target. `on`: the chosen one of two.
static void choice(lgfx::LovyanGFX &screen, const Rect &r, const std::string &text, bool on,
                   const lgfx::VLWfont *font = nullptr, uint32_t behind = BACK) {
  // The usual size, or a smaller one when the word would be cut.
  if (!font) {
    font = big() ? &fTitle : &fSmall;
    screen.setFont(font);
    if (screen.textWidth(text.c_str()) > r.w - 12) screen.setFont(font = big() ? &fSmall : &fTiny);
    if (screen.textWidth(text.c_str()) > r.w - 12) font = &fTiny;
  }

  region(screen, r, [&](lgfx::LovyanGFX &g, int ox, int oy) {
  if (on) tile(g, ox, oy, r.w, r.h, mix(TILE, WARN, 16), WARN, 2, behind);
  else tile(g, ox, oy, r.w, r.h, TILE, EDGE, 1, behind);
  g.setFont(font);
  g.setTextDatum(middle_center);
  g.setTextColor(rgb(on ? WARN : TEXT));
  g.drawString(fitted(g, text, r.w - 12).c_str(), ox + (r.w / 2), oy + (r.h / 2));

  });
}

static void infoLines(lgfx::LovyanGFX &g, const Info &info, int x, int y, int width) {
  g.setFont(&fSmall);
  g.setTextDatum(top_left);
  g.setTextColor(rgb(MUTED));
  int line = big() ? 23 : 17;
  for (const std::string &s : {info.connection, info.wifi, "Panel " + info.version + ", " + info.board})
    if (!s.empty()) g.drawString(fitted(g, s, width).c_str(), x, y), y += line;
}

// A sheet over the buttons, `h` high from the bottom edge, and its colour.
static uint32_t sheetColor() { return mix(BACK, TILE, 70); }
static void sheet(lgfx::LovyanGFX &g, int h) {
  int top = H - h;
  g.fillRect(0, top, W, h, rgb(BACK));
  g.fillSmoothRoundRect(0, top, W, h + 20, 18, rgb(EDGE));
  g.fillSmoothRoundRect(1, top + 1, W - 2, h + 20, 17, rgb(sheetColor()));
  g.fillSmoothRoundRect(W / 2 - 22, top + 7, 44, 5, 2, rgb(MUTED));
}

// The sheet that a swipe up from the bottom edge brings up, over the buttons.
static void menu(lgfx::LovyanGFX &g, const Info &info) {
  // Drawn straight onto the screen: an off-screen copy of the whole sheet needs about 120 KB, which the 2.8" board
  // (no extra memory) often does not have free with Wi-Fi running, and then nothing at all was drawn.
  int h = sheetH(), top = H - h, p = pad();
  sheet(g, h);
  // This panel's name on top, then how it is connected.
  int y = top + (big() ? 20 : 16), line = big() ? 23 : 17;
  g.setFont(&fTitle);
  g.setTextDatum(top_left);
  g.setTextColor(rgb(TEXT));
  g.drawString(fitted(g, info.name.empty() ? std::string(words::tr("Panel")) : info.name, W - 2 * p).c_str(), p, y);
  g.setFont(&fSmall);
  g.setTextColor(rgb(MUTED));
  for (const std::string &s : {info.connection, info.wifi})
    if (!s.empty()) y += line, g.drawString(fitted(g, s, W - 2 * p).c_str(), p, y);
  for (auto &c : {std::make_pair(MENU_SETTINGS, "Settings"), std::make_pair(MENU_LOCK, "Lock"),
                  std::make_pair(MENU_PIN, "Web PIN"), std::make_pair(MENU_MAC, "Mac's IP"), std::make_pair(MENU_CLOSE, "Close")})
    choice(g, spot(c.first), words::tr(c.second), false, nullptr, sheetColor());
}

// The house lights' sheet (version 46), over the buttons after a tap on their tile, or on a fader's (version 52). Five big buttons instead of a
// slider: on a resistive screen (the 2.8" and 2.4") a finger jumps too much to drag one.
static const int HOUSE_LEVELS[] = {0, 25, 50, 75, 100};
static int houseAcross() { return upright() ? 3 : 5; }
static int houseRows() { return (5 + houseAcross() - 1) / houseAcross(); }
static int houseKeyH() { return big() ? 84 : 58; }
static int houseSheetH() { return pad() + houseRows() * (houseKeyH() + gap()) + (big() ? 54 : 42); }

static Rect houseRect(int k) {
  int p = pad(), g = gap(), across = houseAcross(), w = (W - 2 * p - (across - 1) * g) / across, h = houseKeyH();
  int top = H - p - houseRows() * h - (houseRows() - 1) * g;
  return {p + (k % across) * (w + g), top + (k / across) * (h + g), w, h};
}

// Which level is at x, y (0 to 4). A tap above the sheet closes it, as with the menu, and so does the button in the
// sixth place, which only an upright screen has.
static int houseAt(int x, int y) {
  for (int k = 0; k < 5; k++)
    if (inside(houseRect(k), x, y, gap() / 2)) return HOUSE_LEVEL + k;
  if (upright() && inside(houseRect(5), x, y, gap() / 2)) return HOUSE_CLOSE;
  return y < H - houseSheetH() ? HOUSE_CLOSE : NOWHERE;
}

// The tile's strip: how far up its lights are.
static void houseStrip(Button &b) {
  b.hasStrip = b.level >= 0;
  b.strip.clear();
  if (b.level > 0) b.strip.push_back({b.color, b.level});
  if (b.level > 0 && b.level < 100) b.strip.push_back({mix(BACK, 0, 30), 100 - b.level});
}

// `asked`: the level just tapped, until LightUsher has answered; -1 otherwise. `all`: the sheet itself too, not only
// the level and the five buttons, which change while it is open (no flash at every tap).
static void houseSheet(lgfx::LovyanGFX &g, const Button &b, int asked, bool all = true) {
  int p = pad(), y = H - houseSheetH() + (big() ? 20 : 16);
  if (all) {
    sheet(g, houseSheetH());
    if (upright()) choice(g, houseRect(5), words::tr("Close"), false, nullptr, sheetColor());
  }
  g.setFont(&fTitle);
  int most = g.textWidth("100%");
  if (all) {
    g.setTextDatum(top_left);
    g.setTextColor(rgb(TEXT));
    g.drawString(fitted(g, b.label, W - 3 * p - most).c_str(), p, y);
  }
  std::string now = b.level < 0 ? " " : std::to_string(b.level) + "%";
  g.setTextDatum(top_right);
  g.setTextColor(rgb(WARN), rgb(sheetColor()));
  g.setTextPadding(most);
  g.drawString(now.c_str(), W - p, y);
  g.setTextPadding(0);
  for (int k = 0; k < 5; k++)
    choice(g, houseRect(k), std::to_string(HOUSE_LEVELS[k]), HOUSE_LEVELS[k] == (asked >= 0 ? asked : b.level),
           big() ? &fLabel : &fTitle, sheetColor());
}

static std::string minutes(int m) { return m ? std::to_string(m) + " min" : words::tr("never"); }

static void settings(lgfx::LovyanGFX &g, const Info &info) {
  int p = pad();
  g.fillScreen(rgb(BACK));
  g.setFont(&fTitle);
  g.setTextDatum(middle_left);
  g.setTextColor(rgb(TEXT));
  g.drawString(words::tr("Settings"), p, headerH() / 2);
  int after = p + g.textWidth(words::tr("Settings")) + 10;
  choice(g, spot(SET_DONE), words::tr("Done"), true);
  // Which program this is, so a panel can be checked against LightUsher.
  g.setFont(big() ? &fSmall : &fTiny);
  g.setTextColor(rgb(MUTED));
  std::string version = "v" + info.version + (info.built.empty() ? "" : " \xC2\xB7 " + info.built);
  if (g.textWidth(version.c_str()) > spot(SET_DONE).x - 8 - after) version = "v" + info.version;
  g.drawString(fitted(g, version, spot(SET_DONE).x - 8 - after).c_str(), after, headerH() / 2 + 1);
  std::string names[] = {words::tr("Screen"), words::tr("Turn around"), words::tr("PIN lock"), std::string(words::tr("Lock: ")) + minutes(info.lockMinutes)};
  g.setFont(big() || upright() ? &fSmall : &fTiny);
  g.setTextColor(rgb(MUTED));
  for (int row = 0; row < 4; row++) {
    Rect r = spot(SET_WIDE + 2 * row);
    if (upright()) g.setTextDatum(bottom_left), g.drawString(names[row].c_str(), p, r.y - 5);
    else g.setTextDatum(middle_left), g.drawString(fitted(g, names[row], r.x - p - 8).c_str(), p, r.y + r.h / 2);
  }
  choice(g, spot(SET_WIDE), words::tr("Landscape"), !info.upright);
  choice(g, spot(SET_UPRIGHT), words::tr("Portrait"), info.upright);
  choice(g, spot(SET_NORMAL), words::tr("Normal"), !info.turned);
  choice(g, spot(SET_TURNED), words::tr("Upside down"), info.turned);
  choice(g, spot(SET_PIN_OFF), words::tr("Off"), !info.pinLock);
  choice(g, spot(SET_PIN_ON), info.pinLock ? words::tr("New PIN") : words::tr("Set PIN"), info.pinLock);
  choice(g, spot(SET_SOONER), words::tr("Sooner"), false);
  choice(g, spot(SET_LATER), words::tr("Later"), false);
}

// ---- the PIN pad: 1 2 3 / 4 5 6 / 7 8 9 / Cancel 0 Delete

static int dotsH() { return big() ? 56 : 40; }

static Rect keyRect(int s) {
  int p = pad(), g = gap();
  int width = std::min(W - 2 * p, big() ? 380 : 270), left = (W - width) / 2;
  int top = headerH() + dotsH(), w = (width - 2 * g) / 3, h = (H - top - p - 3 * g) / 4;
  int index = s == KEY_CANCEL ? 9 : s == KEY_0 ? 10 : s == KEY_BACK ? 11 : s - KEY_0 - 1;
  return {left + (index % 3) * (w + g), top + (index / 3) * (h + g), w, h};
}

// The pad for the Mac's address: a point in the place of Cancel, which is at the top right then, and OK in its place
// once the address (`okKey`) is whole.
static bool addressKeys;

static int keyAt(int x, int y) {
  if (addressKeys && inside(spot(SET_DONE), x, y, gap() / 2)) return KEY_DONE;
  for (int s = KEY_0; s <= KEY_CANCEL; s++)
    if (inside(keyRect(s), x, y, gap() / 2)) return s;
  return NOWHERE;
}

// When set, the bottom-left key is OK (lit) instead of Cancel: a PIN of 4 to 8 digits is ready to send.
static bool okKey;

// One key of the PIN pad; `down` while a finger is on it.
static void key(lgfx::LovyanGFX &g, int s, bool down) {
  if (s == KEY_DONE) return choice(g, spot(SET_DONE), okKey ? "OK" : words::tr("Cancel"), down || okKey);
  if (addressKeys && s == KEY_CANCEL) return choice(g, keyRect(s), ".", down, &fLabel);
  bool ok = s == KEY_CANCEL && okKey;
  std::string text = s == KEY_CANCEL ? (ok ? "OK" : words::tr("Cancel")) : s == KEY_BACK ? words::tr("Delete") : std::to_string(s - KEY_0);
  choice(g, keyRect(s), text, down || ok, s >= KEY_0 && s <= KEY_9 ? &fLabel : &fSmall);
}

// The band under the title: a dot for each digit typed, or `note` (a wrong PIN, a wait) in red.
static void pinDots(lgfx::LovyanGFX &screen, int typed, const std::string &note) {
  int h = dotsH() - 4;
  region(screen, {0, headerH(), W, h}, [&](lgfx::LovyanGFX &g, int ox, int oy) {
  g.fillRect(ox + (0), oy + (0), W, h, rgb(BACK));
  int cy = h / 2;
  if (!note.empty()) {
    g.setFont(&fSmall);
    g.setTextDatum(middle_center);
    g.setTextColor(rgb(BAD));
    g.drawString(fitted(g, note, W - 2 * pad()).c_str(), ox + (W / 2), oy + (cy));
  } else {
    int r = big() ? 7 : 5, step = r * 4, shown = std::max(4, typed);
    for (int i = 0; i < shown; i++) {
      int cx = W / 2 - (shown - 1) * step / 2 + i * step;
      if (i < typed) g.fillSmoothCircle(ox + (cx), oy + (cy), r, rgb(TEXT));
      else g.drawCircle(ox + (cx), oy + (cy), r, rgb(MUTED));
    }
  }

  });
}

// `typed`: how many digits so far. `note` (a wrong PIN, a wait) shows in red instead of the dots.
static void pinPad(lgfx::LovyanGFX &g, const std::string &title, int typed, const std::string &note) {
  g.fillScreen(rgb(BACK));
  g.setFont(&fTitle);
  g.setTextDatum(middle_center);
  g.setTextColor(rgb(TEXT));
  if (g.textWidth(title.c_str()) > W - 2 * pad()) g.setFont(big() ? &fSmall : &fTiny);
  g.drawString(fitted(g, title, W - 2 * pad()).c_str(), W / 2, headerH() / 2 + 4);
  pinDots(g, typed, note);
  for (int s = KEY_0; s <= KEY_CANCEL; s++) key(g, s, false);
}

// What is typed of the Mac's address, with a line where the next digit goes.
static void addressTyped(lgfx::LovyanGFX &screen, const std::string &typed) {
  int h = dotsH() - 4;
  region(screen, {0, headerH(), W, h}, [&](lgfx::LovyanGFX &g, int ox, int oy) {
  g.fillRect(ox + (0), oy + (0), W, h, rgb(BACK));
  g.setFont(&fLabel);
  g.setTextDatum(middle_center);
  g.setTextColor(rgb(okKey ? WARN : TEXT));
  g.drawString(typed.c_str(), ox + (W / 2), oy + (h / 2));
  int end = W / 2 + g.textWidth(typed.c_str()) / 2 + 3;
  g.fillRect(ox + (end), oy + (h / 2 - (big() ? 12 : 9)), 2, big() ? 24 : 18, rgb(INFO));

  });
}

// The Mac's address, typed by hand (version 49).
static void addressPad(lgfx::LovyanGFX &g, const std::string &title, const std::string &typed) {
  g.fillScreen(rgb(BACK));
  g.setFont(&fTitle);
  g.setTextDatum(middle_left);
  g.setTextColor(rgb(TEXT));
  int room = spot(SET_DONE).x - 2 * pad();
  if (g.textWidth(title.c_str()) > room) g.setFont(big() ? &fSmall : &fTiny);
  g.drawString(fitted(g, title, room).c_str(), pad(), headerH() / 2);
  addressTyped(g, typed);
  for (int s = KEY_0; s <= KEY_DONE; s++) key(g, s, false);
}

// ---- a message from the booth (version 47)

// `s` in lines no wider than `width`, broken between words (a word too long for a line, inside it).
static std::vector<std::string> wrapped(lgfx::LovyanGFX &g, const std::string &s, int width) {
  std::vector<std::string> lines;
  std::string line;
  for (size_t at = 0; at < s.size();) {
    size_t end = std::min(s.find(' ', at), s.size());
    std::string word = s.substr(at, end - at);
    at = end + 1;
    if (word.empty()) continue;
    if (!line.empty() && g.textWidth((line + " " + word).c_str()) <= width) {
      line += " " + word;
      continue;
    }
    if (!line.empty()) lines.push_back(line);
    line = "";
    for (size_t i = 0; i < word.size();) {
      size_t n = 1;
      while (i + n < word.size() && (word[i + n] & 0xC0) == 0x80) n++;  // whole UTF-8 letters
      if (!line.empty() && g.textWidth((line + word.substr(i, n)).c_str()) > width) lines.push_back(line), line = "";
      line += word.substr(i, n), i += n;
    }
  }
  if (!line.empty()) lines.push_back(line);
  return lines;
}

static int noteBar() { return big() ? 44 : 32; }

// The frame and the bar at the top, which flash: amber and dark in turn.
static void noteFrame(lgfx::LovyanGFX &g, bool lit) {
  int b = big() ? 8 : 6;
  uint32_t color = lit ? WARN : mix(BACK, WARN, 22);
  g.fillRect(0, 0, W, noteBar(), rgb(color));
  g.fillRect(0, H - b, W, b, rgb(color));
  g.fillRect(0, noteBar(), b, H - b - noteBar(), rgb(color));
  g.fillRect(W - b, noteBar(), b, H - b - noteBar(), rgb(color));
  g.setFont(&fTitle);
  g.setTextDatum(middle_center);
  g.setTextColor(rgb(lit ? BACK : TEXT));
  g.drawString(fitted(g, words::tr("Message from the booth"), W - 2 * pad()).c_str(), W / 2, noteBar() / 2 + 1);
}

// The text as large as it fits, to be read from across a room.
static void note(lgfx::LovyanGFX &g, const std::string &text, bool lit) {
  int side = big() ? 24 : 16, foot = big() ? 40 : 30, room = H - noteBar() - foot, line = 0;
  g.fillScreen(rgb(BACK));
  noteFrame(g, lit);
  std::vector<std::string> lines;
  g.setFont(&fLabel);
  for (float size : {2.5f, 2.0f, 1.5f, 1.25f, 1.0f}) {
    g.setTextSize(size);
    line = g.fontHeight() + 2;
    lines = wrapped(g, text, W - 2 * side);
    // Not so large that a word has to be broken.
    bool whole = true;
    for (size_t at = 0; at < text.size();) {
      size_t end = std::min(text.find(' ', at), text.size());
      whole = whole && g.textWidth(text.substr(at, end - at).c_str()) <= W - 2 * side;
      at = end + 1;
    }
    if (whole && (int)lines.size() * line <= room) break;
  }
  int most = std::max(1, room / line);
  if ((int)lines.size() > most) lines.resize(most);
  g.setTextDatum(middle_center);
  g.setTextColor(rgb(TEXT));
  int y = noteBar() + (room - (int)lines.size() * line) / 2 + line / 2;
  for (auto &one : lines) g.drawString(one.c_str(), W / 2, y), y += line;
  g.setTextSize(1);
  g.setFont(&fSmall);
  g.setTextColor(rgb(MUTED));
  g.drawString(fitted(g, words::tr("Tap when you have read it"), W - 2 * side).c_str(), W / 2, H - foot / 2 - (big() ? 4 : 3));
}

// ---- the lock screen: a clock, and what is on

static void clock(lgfx::LovyanGFX &screen, const std::string &time, const std::string &date,
                  const std::string &shortDate, const std::string &title, const std::string &on, const char *hint) {
  screen.fillScreen(rgb(BACK));
  int bandH = big() ? 108 : 76, top = H / 2 - bandH / 2 - (big() ? 25 : 18);
  // The time, off screen first so it never flickers; straight onto the screen if there is no memory for that.
  const char *big_text = time.empty() ? title.c_str() : time.c_str();
  region(screen, {0, top, W, bandH}, [&](lgfx::LovyanGFX &g, int ox, int oy) {
  g.fillRect(ox + (0), oy + (0), W, bandH, rgb(BACK));
  g.setFont(&lgfx::fonts::FreeSans24pt7b);
  g.setTextSize(big() ? 1.8f : 1.25f);
  g.setTextDatum(middle_center);
  g.setTextColor(rgb(mix(TEXT, BACK, 28)));
  g.drawString(big_text, ox + (W / 2), oy + (bandH / 2));
  });
  screen.setFont(&fSmall);
  screen.setTextDatum(top_center);
  screen.setTextColor(rgb(MUTED));
  int y = top + bandH + (big() ? 8 : 5);
  if (!date.empty()) {
    screen.setTextColor(rgb(MUTED));
    screen.drawString((screen.textWidth(date.c_str()) <= W - 2 * pad() ? date : shortDate).c_str(), W / 2, y);
    y += big() ? 26 : 20;
    screen.setTextColor(rgb(MUTED));
  }
  if (!time.empty()) screen.drawString(fitted(screen, title, W - 2 * pad()).c_str(), W / 2, y), y += big() ? 26 : 20;
  if (!on.empty()) {
    screen.setTextColor(rgb(GOOD));
    screen.drawString(fitted(screen, on, W - 2 * pad()).c_str(), W / 2, y);
  }
  screen.setFont(&fSmall);
  screen.setTextDatum(bottom_center);
  screen.setTextColor(rgb(MUTED));
  screen.drawString(hint, W / 2, H - pad());
}

}  // namespace ui
