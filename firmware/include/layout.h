// The buttons on the screen. They come from the helper's config.json, over USB, as plain text:
//   S <brightness 1-100> <upside down 0|1> <title>
//   B <id> <label> <icon> <RRGGBB> <group> <OSC> <OSC when switched off> [<strip>]     (fields separated by tabs)
// <strip> (version 8, from LightUsher): the colours the scene puts on stage, RRGGBB:percent, comma-separated.
// The panel keeps the last layout in its own memory, so it starts with the right buttons even without the Mac.
// No Arduino code in here: preview/ and the tests use it on a Mac.
#pragma once
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include <string>
#include <vector>

#include "fonts_generated.h"

struct Button {
  std::string id, label, group, send, sendOff;
  uint16_t icon = 0;
  uint32_t color = 0x8A93A0;
  int level = -1;  // of a tile with a sheet of levels, 0 to 100; -1: LightUsher has not said
  bool hasStrip = false;  // false: draw none; true and empty: the scene leaves everything dark
  std::vector<std::pair<uint32_t, int>> strip;
  bool toggle() const { return !sendOff.empty(); }
  // The house lights (version 46), the stage and the groups with a fader on Live (version 52): a tap opens the levels.
  bool hasLevels() const { return id == "@house" || id == "@stage" || id.rfind("@f.", 0) == 0; }
};

struct Layout {
  static const size_t MAX_BUTTONS = 36, MAX_TEXT = 16000;
  int brightness = 60;
  bool upsideDown = false;
  std::string title;
  std::vector<Button> buttons;

  static uint32_t hash(const std::string &text) {  // FNV-1a, the same as in helper.py
    uint32_t h = 2166136261u;
    for (unsigned char c : text) h = (h ^ c) * 16777619u;
    return h;
  }

  // Leaves *this alone and returns false when the text makes no sense.
  bool parse(const std::string &text) {
    Layout next;
    size_t at = 0;
    while (at < text.size()) {
      size_t end = text.find('\n', at);
      if (end == std::string::npos) end = text.size();
      std::vector<std::string> f(1);
      for (size_t i = at; i < end; i++)
        if (text[i] == '\t') f.emplace_back();
        else f.back() += text[i];
      at = end + 1;
      if (f[0] == "S" && f.size() == 4) {
        next.brightness = atoi(f[1].c_str()), next.upsideDown = f[2] == "1", next.title = f[3];
      } else if (f[0] == "B" && (f.size() == 8 || f.size() == 9)) {
        Button b;
        b.id = f[1], b.label = f[2], b.group = f[5], b.send = f[6], b.sendOff = f[7];
        for (const IconName &n : ICON_NAMES)
          if (f[3] == n.name) b.icon = n.code;
        b.color = strtoul(f[4].c_str(), nullptr, 16);
        if (f.size() == 9) {
          b.hasStrip = true;
          for (size_t p = 0; p < f[8].size() && b.strip.size() < 6;) {
            size_t comma = f[8].find(',', p);
            std::string part = f[8].substr(p, comma == std::string::npos ? std::string::npos : comma - p);
            size_t colon = part.find(':');
            if (colon != std::string::npos)
              b.strip.push_back({(uint32_t)strtoul(part.substr(0, colon).c_str(), nullptr, 16), atoi(part.c_str() + colon + 1)});
            if (comma == std::string::npos) break;
            p = comma + 1;
          }
        }
        next.buttons.push_back(b);
      } else {
        return false;
      }
    }
    if (next.buttons.empty() || next.buttons.size() > MAX_BUTTONS) return false;
    *this = next;
    return true;
  }
};
