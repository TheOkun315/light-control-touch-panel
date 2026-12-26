// The panel's side of a room without HouseLights (include/rooms.h) on a Mac, told what to do by test_rooms.py:
//   KEY <key> | KEEP <address> | CALL <address> <line> | ROOM <button ids> | PRESS <button id> | WANT 0|1
#include <CommonCrypto/CommonHMAC.h>
#include <iostream>
#include <sstream>
#include <time.h>

#include "../firmware/include/rooms.h"

int main() {
  rooms::Hub hub;
  std::string key, typed;
  bool want = true;
  auto hex = [](const uint8_t *b, size_t n) {
    std::string out;
    char two[3];
    for (size_t i = 0; i < n; i++) snprintf(two, 3, "%02x", b[i]), out += two;
    return out;
  };
  hub.now = [] {
    timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint32_t)(t.tv_sec * 1000 + t.tv_nsec / 1000000);
  };
  hub.random = [&] {
    uint8_t b[16];
    arc4random_buf(b, 16);
    return hex(b, 16);
  };
  hub.prove = [&](const std::string &text) {
    uint8_t out[32];
    CCHmac(kCCHmacAlgSHA256, key.data(), key.size(), text.data(), text.size(), out);
    return hex(out, 32);
  };
  hub.found = [](const std::string &address) { std::cout << "#found " << address << std::endl; };
  hub.say = [](const std::string &line) { std::cout << line << std::endl; };
  fcntl(0, F_SETFL, O_NONBLOCK);
  for (bool was = false;;) {
    char c;
    ssize_t n;
    while ((n = read(0, &c, 1)) == 1) {
      if (c != '\n') {
        typed += c;
        continue;
      }
      std::istringstream in(typed);
      typed.clear();
      std::string what, word, rest;
      in >> what;
      if (what == "KEY") in >> key;
      if (what == "KEEP") in >> word, hub.remember(word);
      if (what == "WANT") in >> want;
      if (what == "CALL") in >> word, std::getline(in >> std::ws, rest), hub.call(word, rest);
      if (what == "PRESS") in >> word, hub.press(word);
      if (what == "ROOM") {
        std::vector<std::string> ids;
        while (in >> word) ids.push_back(word);
        hub.room(rooms::lightsOf(ids));
      }
    }
    if (n == 0) return 0;
    hub.step(want);
    if (hub.there() != was) was = !was, std::cout << (was ? "#there" : "#gone") << std::endl;
    usleep(5000);
  }
}
