// Turns a message written the way lighting apps' manuals write them ("/output/master 0.5") into an OSC packet.
// No Arduino code in here, so it is also tested on the Mac (tests/).
#pragma once
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

// Returns the packet length, or 0 if the text is not a message or does not fit.
static inline size_t oscEncode(const char *text, size_t len, uint8_t *out, size_t cap) {
  char buf[192];
  while (len && *text == ' ') text++, len--;
  if (!len || len >= sizeof buf || *text != '/') return 0;
  memcpy(buf, text, len);
  buf[len] = 0;

  const int MAX_ARGS = 4;
  char *args[MAX_ARGS];
  int argc = 0;
  char *save = nullptr;
  char *address = strtok_r(buf, " ", &save);
  for (char *a; (a = strtok_r(nullptr, " ", &save));) {
    if (argc == MAX_ARGS) return 0;
    args[argc++] = a;
  }

  size_t n = 0;
  auto str = [&](const char *s) {  // text, a zero, then zeros up to a multiple of 4
    size_t l = strlen(s), padded = (l / 4 + 1) * 4;
    if (n + padded > cap) return false;
    memset(out + n, 0, padded);
    memcpy(out + n, s, l);
    n += padded;
    return true;
  };
  auto number = [](const char *s, float &v) {
    char *end;
    v = strtof(s, &end);
    return end != s && *end == 0;
  };

  char tags[MAX_ARGS + 2] = ",";
  float v;
  for (int i = 0; i < argc; i++) tags[i + 1] = number(args[i], v) ? 'f' : 's';
  if (!str(address) || !str(tags)) return 0;
  for (int i = 0; i < argc; i++) {
    if (!number(args[i], v)) {
      if (!str(args[i])) return 0;
      continue;
    }
    uint32_t bits;
    memcpy(&bits, &v, 4);
    if (n + 4 > cap) return 0;
    for (int s = 24; s >= 0; s -= 8) out[n++] = bits >> s;
  }
  return n;
}
