// The panel's search for the Mac (include/mac.h) on a Mac, told what to do by test_mac.py:
//   KEY <key> | LOOK <own address> <mask> | STOP | TYPE <keys, < deletes>
#include <CommonCrypto/CommonHMAC.h>
#include <iostream>
#include <sstream>
#include <time.h>

#include "../firmware/include/mac.h"

int main() {
  mac::Finder finder;
  std::string key, typed;
  uint32_t own = 0, mask = 0;
  bool want = false;
  auto hex = [](const uint8_t *b, size_t n) {
    std::string out;
    char two[3];
    for (size_t i = 0; i < n; i++) snprintf(two, 3, "%02x", b[i]), out += two;
    return out;
  };
  finder.now = [] {
    timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint32_t)(t.tv_sec * 1000 + t.tv_nsec / 1000000);
  };
  finder.random = [&] {
    uint8_t b[16];
    arc4random_buf(b, 16);
    return hex(b, 16);
  };
  finder.prove = [&](const std::string &text) {
    uint8_t out[32];
    CCHmac(kCCHmacAlgSHA256, key.data(), key.size(), text.data(), text.size(), out);
    return hex(out, 32);
  };
  finder.found = [](const std::string &address, uint16_t port) { std::cout << "#found " << address << " " << port << std::endl; };
  auto number = [](const std::string &text) {
    in_addr a = {};
    inet_pton(AF_INET, text.c_str(), &a);
    return ntohl(a.s_addr);
  };
  fcntl(0, F_SETFL, O_NONBLOCK);
  for (;;) {
    char c;
    ssize_t n;
    while ((n = read(0, &c, 1)) == 1) {
      if (c != '\n') {
        typed += c;
        continue;
      }
      std::istringstream in(typed);
      typed.clear();
      std::string what, word, other;
      in >> what;
      if (what == "KEY") in >> key;
      if (what == "LOOK") in >> word >> other, own = number(word), mask = number(other), want = true;
      if (what == "STOP") want = false;
      if (what == "TYPE") {
        in >> word;
        std::string address;
        for (char k : word) {
          if (k != '<') address = mac::type(address, k);
          else if (!address.empty()) address.pop_back();
        }
        std::cout << address << (mac::valid(address) ? " ok" : " no") << std::endl;
      }
    }
    if (n == 0) return 0;
    finder.step(want, "A1B2C3D4E5F6", own, mask);
    usleep(3000);
  }
}
