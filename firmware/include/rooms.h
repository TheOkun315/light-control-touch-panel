// A room panel without HouseLights: it asks a building hub (hub/) itself, so the lights in a room still work with the Mac off.
//
// It needs nothing it does not have. HouseLights names a room's buttons after their lights (l_00158d0001a2b3c4_1, and room_all
// for all of them), the panel keeps its buttons over a restart, and its key is the one the hubs were given. A hub says every few
// seconds on the network where it is. The hub's lines are described at the top of hub/firmware/src/main.cpp.
//
// Plain sockets and no Arduino in here: panel/tests runs it on a Mac against the hub's real program.
#pragma once
#ifdef ARDUINO
#include <lwip/sockets.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/select.h>
#include <sys/socket.h>
#endif
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>

#include <algorithm>
#include <functional>
#include <map>
#include <string>
#include <vector>

#ifndef ROOMS_BACK_MS  // how long to stay with a helper before trying the main hub again
#define ROOMS_BACK_MS 30000
#endif

namespace rooms {

static const uint16_t PORT = 7703;
static const char *const ALL = "room_all";

/** The light a button stands for, as a hub names it: 00158D0001A2B3C4:1. Empty for any other button. */
inline std::string lightOf(const std::string &id) {
  if (id.size() < 20 || id.size() > 22 || id.compare(0, 2, "l_") || id[18] != '_') return "";
  std::string light = id.substr(2);
  light[16] = ':';
  for (size_t i = 0; i < light.size(); i++) {
    if (i == 16) continue;
    if (i > 16 ? !isdigit((unsigned char)light[i]) : !isxdigit((unsigned char)light[i])) return "";
    light[i] = toupper((unsigned char)light[i]);
  }
  return light;
}

inline std::string buttonOf(const std::string &light) {
  std::string id = "l_" + light;
  for (char &c : id) c = c == ':' ? '_' : tolower((unsigned char)c);
  return id;
}

/** The lights of the room these buttons are for; none when they are not a room's. */
inline std::vector<std::string> lightsOf(const std::vector<std::string> &ids) {
  std::vector<std::string> lights;
  for (auto &id : ids) {
    std::string light = lightOf(id);
    if (!light.empty()) lights.push_back(light);
  }
  return lights;
}

/** The connection to a hub. step() is called again and again from a task of its own: it may wait a second or two. */
class Hub {
 public:
  std::function<uint32_t()> now;                                  // milliseconds
  std::function<std::string(const std::string &)> prove;          // HMAC-SHA256 with the panel key, in hex
  std::function<std::string()> random;                            // 32 hex digits
  std::function<void(const std::string &)> found;                 // the address of the main hub, once it has proven the key
  std::function<void(const std::string &)> say;                   // lines for the panel, as HouseLights would send them

  bool there() const { return fd >= 0; }

  /** Somebody on the network at `address` says this. Not believed before they have proven the key. */
  void call(const std::string &address, const std::string &line) {
    if (line.compare(0, 21, "HELLO:houselights-hub")) return;
    Known *k = nullptr;
    for (auto &one : known)
      if (one.address == address) k = &one;
    if (!k) {
      if (known.size() >= 8) known.erase(std::min_element(known.begin(), known.end(), [](auto &a, auto &b) { return (int32_t)(a.heardAt - b.heardAt) < 0; }));
      known.push_back({address});
      k = &known.back();
    }
    k->main = line.find(":main:") != std::string::npos;
    k->heardAt = now();
  }

  /** Where a hub was when the panel last knew. Its calls can get lost on the Wi-Fi for a while, so this is tried first. */
  void remember(const std::string &address) {
    if (address.empty() || address == kept.address) return;
    kept = {address, true};
  }

  /** The room's lights, whenever the buttons change. */
  void room(const std::vector<std::string> &lights) {
    if (lights == wanted) return;
    wanted = lights;
    on.clear(), pending.clear();
    askedAt = 0, ready = false;
  }

  /** A tap: off if any of the button's lights is on, else on. */
  void press(const std::string &id) {
    std::vector<std::string> lights;
    if (id == ALL) lights = wanted;
    else if (std::string light = lightOf(id); std::find(wanted.begin(), wanted.end(), light) != wanted.end()) lights = {light};
    if (fd < 0 || !ready || lights.empty()) return say("ERR:" + id + ":No connection to the hub");
    bool lit = std::any_of(lights.begin(), lights.end(), [&](auto &l) { return on.count(l) && on[l]; });
    std::string lines;
    for (auto &l : lights) lines += "SET:" + l + (lit ? ":off\n" : ":on\n");
    if (!send(lines)) return say("ERR:" + id + ":No connection to the hub");
    pending[id] = {!lit, now(), lights};
    say("ACK:" + id);
  }

  /** `wantedNow`: nobody else answers this panel, so a hub should. */
  void step(bool wantedNow) {
    if (!wantedNow || wanted.empty()) return close();
    if (fd < 0) return connect();
    char part[256];
    int n;
    while ((n = recv(fd, part, sizeof part, 0)) > 0) {
      for (int i = 0; i < n; i++) {
        if (part[i] == '\n') hear(line), line.clear();
        else if (line.size() < 200) line += part[i];
      }
      if (fd < 0) return;
    }
    if (n == 0 || (errno != EAGAIN && errno != EWOULDBLOCK) || now() - heardAt > LOST_MS) return close();
    if (!main && pending.empty() && now() - reachedAt > BACK_MS && mainCalling()) return close();  // the next step goes there
    if (now() - helloAt > HELLO_MS && send("HELLO:panel\n")) helloAt = now();
    if ((!askedAt || now() - askedAt > ASK_MS) && send("LIGHTS\n")) askedAt = now() | 1;
    for (auto p = pending.begin(); p != pending.end();) {
      if (now() - p->second.at <= ANSWER_MS) {
        ++p;
        continue;
      }
      say("ERR:" + p->first + ":" + (p->second.lights.size() > 1 ? "Some lights did not answer" : "The light did not answer"));
      p = pending.erase(p);
    }
  }

  void close() {
    if (fd >= 0) ::close(fd);
    fd = -1;
    line.clear(), pending.clear();
    on.clear(), ready = false;  // somebody may use the switch on the wall before the hub is back
  }

 private:
  static const uint32_t HELLO_MS = 1500, BACK_MS = ROOMS_BACK_MS, LOST_MS = 6000, ASK_MS = 20000, ANSWER_MS = 4000, STALE_MS = 20000, AGAIN_MS = 5000;
  struct Known {
    std::string address;
    bool main = false;
    uint32_t heardAt = 0, failedAt = 0;
  };
  struct Tap {
    bool want;
    uint32_t at;
    std::vector<std::string> lights;  // those that have not said so yet
  };
  int fd = -1;
  bool ready = false;  // it has said how every light is
  bool main = false;   // it is the main hub, which has every light
  std::vector<Known> known;
  Known kept;
  std::string reached;
  std::vector<std::string> wanted;
  std::map<std::string, bool> on;
  std::map<std::string, Tap> pending;
  std::string line;
  uint32_t heardAt = 0, helloAt = 0, askedAt = 0, reachedAt = 0;

  bool fresh(const Known &k) { return now() - k.heardAt <= STALE_MS && (!k.failedAt || now() - k.failedAt >= AGAIN_MS); }
  Known *mainCalling() {
    for (auto &k : known)
      if (k.main && fresh(k)) return &k;
    return nullptr;
  }

  bool send(const std::string &text) {
#ifdef MSG_NOSIGNAL
    int flags = MSG_NOSIGNAL;
#else
    int flags = 0;
#endif
    if (fd >= 0 && ::send(fd, text.data(), text.size(), flags) == (ssize_t)text.size()) return true;
    close();
    return false;
  }

  /** Waits for a line that starts so. */
  std::string waitFor(const char *start, uint32_t ms) {
    uint32_t since = now();
    std::string got;
    while (now() - since < ms) {
      fd_set set;
      FD_ZERO(&set);
      FD_SET(fd, &set);
      timeval wait = {0, 100000};
      if (select(fd + 1, &set, nullptr, nullptr, &wait) <= 0) continue;
      char c;
      if (recv(fd, &c, 1, 0) != 1) return "";
      if (c != '\n') {
        if (got.size() < 200) got += c;
        continue;
      }
      if (!got.compare(0, strlen(start), start)) return got;
      if (!got.compare(0, 4, "ERR:")) return "";
      got.clear();
    }
    return "";
  }

  /** The main hub that calls, else where one was last, else another one that calls. */
  void connect() {
    Known *best = mainCalling();
    if (!best && !kept.address.empty() && (!kept.failedAt || now() - kept.failedAt >= AGAIN_MS)) best = &kept;
    for (auto &k : known)
      if (!best && fresh(k)) best = &k;
    if (!best) return;
    if (reach(best->address)) {
      reachedAt = now();
      return;
    }
    close();
    best->failedAt = now() | 1;
  }

  bool reach(const std::string &address) {
    sockaddr_in to = {};
    to.sin_family = AF_INET, to.sin_port = htons(PORT);
    if (inet_pton(AF_INET, address.c_str(), &to.sin_addr) != 1 || (fd = socket(AF_INET, SOCK_STREAM, 0)) < 0) return false;
    int yes = 1;
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &yes, sizeof yes);
#ifdef SO_NOSIGPIPE
    setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &yes, sizeof yes);
#endif
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) | O_NONBLOCK);
    if (::connect(fd, (sockaddr *)&to, sizeof to) && errno != EINPROGRESS) return false;
    fd_set set;
    FD_ZERO(&set);
    FD_SET(fd, &set);
    timeval wait = {1, 500000};
    int failed = 0;
    socklen_t size = sizeof failed;
    if (select(fd + 1, nullptr, &set, nullptr, &wait) != 1 || getsockopt(fd, SOL_SOCKET, SO_ERROR, &failed, &size) || failed) return false;
    std::string challenge = waitFor("CHALLENGE:", 2000), own = random();
    if (challenge.size() != 42) return false;
    // The address is part of the proof: somebody else on the network cannot pass it on to the real hub.
    if (!send("KEY:" + prove("room:" + challenge.substr(10) + ":" + address) + ":" + own + "\n")) return false;
    if (waitFor("OK:key:", 2000) != "OK:key:" + prove("house:" + own)) return false;
    line.clear();
    heardAt = now(), helloAt = askedAt = 0, ready = main = false, reached = address;
    if (!send("HELLO:panel\nLIGHTS\n")) return false;
    helloAt = now(), askedAt = now() | 1;
    return true;
  }

  void hear(const std::string &said) {
    if (!said.compare(0, 6, "HELLO:")) {
      heardAt = now();
      bool was = main;
      main = said.find(":main:") != std::string::npos;
      if (main && !was) found(reached);
      if (ready) say("HUB:1");
      return;
    }
    if (!said.compare(0, 7, "LIGHTS:")) {
      if (!ready) ready = true, say("HUB:1");
      return;
    }
    if (!said.compare(0, 4, "ERR:")) {
      // It does not say which one: they all went the same way.
      for (auto &p : pending) say("ERR:" + p.first + ":The hub could not switch it");
      return pending.clear();
    }
    size_t last = said.rfind(':');
    if (said.compare(0, 6, "LIGHT:") || last < 7) return;
    std::string light = said.substr(6, last - 6), state = said.substr(last + 1);
    if (state == "?" || std::find(wanted.begin(), wanted.end(), light) == wanted.end()) return;
    on[light] = state == "on";
    say("STATE:" + buttonOf(light) + (on[light] ? ":1" : ":0"));
    bool any = std::any_of(on.begin(), on.end(), [](auto &one) { return one.second; });
    say(std::string("STATE:") + ALL + (any ? ":1" : ":0"));
    for (auto p = pending.begin(); p != pending.end();) {
      auto &left = p->second.lights;
      if (p->second.want == on[light]) left.erase(std::remove(left.begin(), left.end(), light), left.end());
      p = left.empty() ? pending.erase(p) : std::next(p);
    }
  }
};

}  // namespace rooms
