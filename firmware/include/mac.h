// Finding the Mac again when its address has changed (program 49). A panel keeps the address it was given with its Wi-Fi
// settings, but a router can give the Mac another one at any time, and most panels hang on a wall.
//
// While nobody answers at the kept address, the panel asks the whole network, and HouseLights answers (whereis.rs):
//   HOUSELIGHTS?:<panel id>:<32 random hex digits>                                        UDP, port 7704
//   HOUSELIGHTS:<web port>:<HMAC-SHA256(panel key, "mac:<those digits>:<the Mac's address>:<web port>")>
// Only a HouseLights with this panel's key can answer, and only for the address it answers from: the panel sends the web
// remote's PIN there next. Some networks do not pass a question to everyone on; then every address nearby is asked by itself.
//
// Plain sockets and no Arduino in here: panel/tests runs it on a Mac. step() never waits.
#pragma once
#ifdef ARDUINO
#include <lwip/sockets.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#endif
#include <fcntl.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <functional>
#include <string>

#ifndef MAC_SWEEP_STEP_MS  // between two neighbours: a question to a new address needs a moment to find its way
#define MAC_SWEEP_STEP_MS 40
#endif

namespace mac {

static const uint16_t PORT = 7704;

/** What is typed so far of an address, with one more key; unchanged when that key makes no sense there. */
inline std::string type(const std::string &typed, char key) {
  size_t last = typed.rfind('.');
  std::string part = last == std::string::npos ? typed : typed.substr(last + 1);
  int dots = 0;
  for (char c : typed) dots += c == '.';
  if (key == '.') return part.empty() || dots == 3 ? typed : typed + ".";
  if (part == "0" || part.size() >= 3 || atoi((part + key).c_str()) > 255) return typed;
  // The point comes by itself after three digits.
  return typed + key + (part.size() == 2 && dots < 3 ? "." : "");
}

/** A whole address that a Mac can have. */
inline bool valid(const std::string &address) {
  in_addr a;
  if (inet_pton(AF_INET, address.c_str(), &a) != 1) return false;
  uint8_t first = ntohl(a.s_addr) >> 24;
  return first > 0 && first != 127 && first < 224;
}

class Finder {
 public:
  std::function<uint32_t()> now;                                // milliseconds
  std::function<std::string()> random;                          // 32 hex digits
  std::function<std::string(const std::string &)> prove;        // HMAC-SHA256 with the panel key, in hex
  std::function<void(const std::string &, uint16_t)> found;     // HouseLights' address and port, proven

  /** Again and again. `wanted`: nobody answers. `own`, `mask`: this panel's address and network, as numbers. */
  void step(bool wanted, const std::string &id, uint32_t own, uint32_t mask) {
    if (!wanted || !own) return stop();
    if (fd < 0 && !start()) return;
    listen();
    uint32_t looking = now() - since;
    if (!asked || now() - askedAt >= (looking < 30000 ? 3000u : 10000u)) {
      asked = true, askedAt = now();
      ask(id, INADDR_BROADCAST);
      ask(id, own | ~mask);
    }
    // The neighbours one by one, unless HouseLights has answered (a panel with an old PIN goes on asking).
    if (next < 0 && !heard && looking >= SWEEP_AFTER_MS && (!swept || now() - sweptAt >= SWEEP_AGAIN_MS)) next = 0;
    if (next < 0 || now() - oneAt < SWEEP_STEP_MS) return;
    oneAt = now();
    // The whole network, but at most 1022 neighbours (/22, which some routers give a home): the 254 nearest first.
    uint32_t hosts = ~(mask | 0xFFFFFC00), at = ((own & hosts & ~0xFFu) + next) & hosts, to = (own & ~hosts) | at;
    if (to != own && at != 0 && at != hosts) ask(id, to);
    if ((uint32_t)++next > hosts || heard) next = -1, swept = true, sweptAt = now();
  }

  void stop() {
    if (fd >= 0) ::close(fd);
    fd = -1;
  }

 private:
  static const uint32_t SWEEP_AFTER_MS = 8000, SWEEP_AGAIN_MS = 300000, SWEEP_STEP_MS = MAC_SWEEP_STEP_MS;
  int fd = -1, next = -1;
  bool tried = false, asked = false, swept = false, heard = false;
  uint32_t since = 0, askedAt = 0, sweptAt = 0, oneAt = 0;
  std::string number;

  bool start() {
    if (tried && now() - since < 1000) return false;  // no socket was free: not at every pass
    tried = true, since = now();
    if ((fd = socket(AF_INET, SOCK_DGRAM, 0)) < 0) return false;
    int yes = 1;
    setsockopt(fd, SOL_SOCKET, SO_BROADCAST, &yes, sizeof yes);
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) | O_NONBLOCK);
    number = random();
    asked = swept = heard = false, next = -1;
    return true;
  }

  // Nothing to do when it cannot be sent: it is asked again soon.
  void ask(const std::string &id, uint32_t address) {
    sockaddr_in to = {};
    to.sin_family = AF_INET, to.sin_port = htons(PORT), to.sin_addr.s_addr = htonl(address);
    std::string text = "HOUSELIGHTS?:" + id + ":" + number;
    sendto(fd, text.data(), text.size(), 0, (sockaddr *)&to, sizeof to);
  }

  void listen() {
    // A few at a time: a flood of nonsense must not keep the touch loop here.
    for (int i = 0; i < 4; i++) {
      char text[120], address[16];
      sockaddr_in from = {};
      socklen_t size = sizeof from;
      int n = recvfrom(fd, text, sizeof text, MSG_DONTWAIT, (sockaddr *)&from, &size);
      if (n <= 0) return;
      std::string said(text, n);
      size_t colon = said.find(':', 12);
      if (said.compare(0, 12, "HOUSELIGHTS:") || colon == std::string::npos || colon > 17) continue;
      std::string port = said.substr(12, colon - 12);
      int web = atoi(port.c_str());
      if (web < 1 || web > 65535 || !inet_ntop(AF_INET, &from.sin_addr, address, sizeof address)) continue;
      if (said.substr(colon + 1) != prove("mac:" + number + ":" + address + ":" + port)) continue;
      heard = true;
      found(address, web);
    }
  }
};

}  // namespace mac
