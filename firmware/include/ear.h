// The 4" board's microphone as an ear for HouseLights' Follow the band (program 40). UNTESTED with a live band.
//
// HouseLights asks with "EAR:1" (again every second while it wants to hear); after five seconds without asking, the
// panel stops listening. While listening, it works out what HouseLights needs to follow a beat, 100 times a second:
// how sharply the sound changes and how loud it is, each in half-decibel steps. Every half second it sends one line:
//   EAR:<count>:<gain>:<200 hex digits: 50 pairs of change, loudness>
// over USB, or posted to /api/panel/ear over Wi-Fi. No sound leaves the panel, only these numbers.
//
// Wiring, from the Chat bot project's tests on this board (the maker's table has the two data pins the wrong way
// round): ES8311 codec at 0x18 on the touch screen's I2C bus (SDA 16, SCL 15); I2S MCLK 4, BCLK 5, WS 7, and the
// microphone's data into the ESP32 on 6. The codec's left slot is the microphone. The speaker amplifier (pin 1) stays off.
#pragma once
#if PANEL_EAR && defined(BOARD_ES3C40P)
#include <Arduino.h>
#include <Wire.h>
#include <driver/i2s_std.h>

#include <atomic>
#include <mutex>

namespace ear {

constexpr uint32_t RATE = 16000;
constexpr int HOP = RATE / 100;  // 10 ms, as HouseLights listens
constexpr int BATCH = 50;        // frames a line: half a second
constexpr uint8_t CODEC = 0x18;
constexpr uint32_t WANT_FOR_MS = 5000;
// The microphone's gain, in 6 dB steps from 0 dB (0) to 42 dB (7). A band is loud: start low, and let the panel
// step it down when the sound clips and up when it has been quiet for two seconds.
constexpr int8_t START_GAIN = 3;

static bool started, failed, powered;
static std::atomic<bool> listening{false};
static uint32_t askedAt;
static std::atomic<int8_t> gain{START_GAIN}, gainWanted{START_GAIN};
static i2s_chan_handle_t rx;
static std::atomic<uint8_t> loudest{0};  // the loudest frame since level() last asked, in the lines' half-dB steps
static std::mutex outLock;
static String out;  // finished lines not sent yet (only the newest few are kept)

static bool put(uint8_t reg, uint8_t value) {
  Wire.beginTransmission(CODEC);
  Wire.write(reg), Wire.write(value);
  return Wire.endTransmission() == 0;
}

static uint8_t get(uint8_t reg) {
  Wire.beginTransmission(CODEC);
  Wire.write(reg);
  Wire.endTransmission(false);
  Wire.requestFrom(CODEC, (uint8_t)1);
  return Wire.available() ? Wire.read() : 0;
}

// The codec as an I2S slave with MCLK = 256 x the rate, 16-bit, analog microphone; the register sequence follows
// Espressif's es8311 driver, as in the Chat bot project. The speaker side is muted.
static bool startCodec() {
  if (!put(0x00, 0x1F)) return false;
  delay(20);
  put(0x00, 0x00), put(0x00, 0x80);
  put(0x01, 0x3F);
  put(0x06, get(0x06) & ~0x20);
  put(0x02, get(0x02) & 0x07);
  put(0x03, 0x10), put(0x04, 0x10), put(0x05, 0x00);
  put(0x06, (get(0x06) & 0xE0) | 3);
  put(0x07, get(0x07) & 0xC0);
  put(0x08, 0xFF);
  put(0x00, get(0x00) & 0xBF);
  put(0x09, (get(0x09) & 0xE3) | (3 << 2));
  put(0x0A, (get(0x0A) & 0xE3) | (3 << 2));
  put(0x0D, 0x01), put(0x0E, 0x02), put(0x12, 0x00), put(0x13, 0x10);
  put(0x1C, 0x6A);  // ADC: bypass EQ, cancel DC offset
  put(0x37, 0x08);
  put(0x0B, 0x00), put(0x0C, 0x00), put(0x10, 0x1F), put(0x11, 0x7F), put(0x1B, 0x0A), put(0x15, 0x40), put(0x45, 0x00);
  put(0x09, get(0x09) & ~0x40), put(0x0A, get(0x0A) & ~0x40);
  put(0x14, 0x1A);  // analog microphone on MIC1P/N, gain stage on
  put(0x17, 0xD7);  // ADC digital volume +12 dB (0xBF = 0 dB): the microphone is quiet, as the Chat bot's guide says
  put(0x16, START_GAIN);
  put(0x32, 0x00);                // speaker volume off
  put(0x31, get(0x31) | 0x60);    // and muted
  return true;
}

static void listen(void *) {
  static int16_t block[HOP * 2];
  static char line[24 + BATCH * 4 + 2];
  float previous = 0;
  int frames = 0, quiet = 0;
  int32_t peak = 0;
  uint32_t count = 0;
  for (;;) {
    // The I2S channel stays on once started (its MCLK is the codec's clock, needed before and while the codec is set
    // up); when nobody listens, nothing is read and the oldest audio simply drops.
    if (!listening) {
      frames = 0, peak = 0;
      vTaskDelay(pdMS_TO_TICKS(50));
      continue;
    }
    size_t got = 0;
    if (i2s_channel_read(rx, block, sizeof block, &got, pdMS_TO_TICKS(100)) != ESP_OK || got != sizeof block) continue;
    if (frames == 0) snprintf(line, sizeof line, "EAR:%lu:%d:", (unsigned long)count, (int)gain.load());
    float energy = 0, change = 0;
    for (int i = 0; i < HOP; i++) {
      int16_t v = block[2 * i];
      peak = max(peak, (int32_t)abs(v));
      float s = v / 32768.0f;
      energy += s * s, change += (s - previous) * (s - previous);
      previous = s;
    }
    auto code = [](float x) { return (int)constrain(lroundf((10 * log10f(x / HOP + 1e-13f) + 120) * 2), 0L, 255L); };
    size_t at = strlen(line);
    int loud = code(energy);
    snprintf(line + at, sizeof line - at, "%02x%02x", code(change), loud);
    if (loud > loudest) loudest = loud;
    if (++frames < BATCH) continue;
    frames = 0, count++;
    // Clipping: a step down now. Quiet (below 1/16 of full) for two seconds: a step up.
    int8_t g = gain;
    if (peak > 30000 && g > 0) g--, quiet = 0;
    else if (peak < 2048 && ++quiet >= 4 && g < 7) g++, quiet = 0;
    else if (peak >= 2048) quiet = 0;
    gainWanted = g, peak = 0;
    std::lock_guard<std::mutex> hold(outLock);
    if (out.length() > 4 * (sizeof line)) out = out.substring(out.indexOf('\n') + 1);
    out += line;
    out += '\n';
  }
}

// HouseLights asked to hear (an "EAR:1" line).
inline void want() { askedAt = millis(), askedAt = askedAt ? askedAt : 1; }

// The codec's microphone side off: analog, gain stage and ADC powered down (review 9: an ear asked for once must not
// stay on). startCodec() resets and powers it again.
static void stopCodec() {
  put(0x14, 0x00);  // microphone gain stage off
  put(0x0E, 0xFF);  // analog ADC and PGA powered down
  put(0x0D, 0xFC);  // analog references down
}

// In the touch loop (the codec shares the touch chip's I2C bus): starts the first time it is wanted, powers the
// microphone down when no longer asked and up again when asked, and changes the gain between lines.
inline void service() {
  bool wanted = askedAt && millis() - askedAt < WANT_FOR_MS;
  if (!wanted && powered) {
    listening = false;
    stopCodec();
    powered = false;
    Serial.println("#ear: stopped");
  }
  if (wanted && started && !powered) {
    if (!startCodec()) return;
    gain = gainWanted = START_GAIN;
    powered = true;
  }
  if (wanted && !started && !failed) {
    // The clock first, then the codec: the ES8311 is set up while its MCLK runs (the Chat bot's guide).
    i2s_chan_config_t channel = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    i2s_std_config_t standard = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(RATE),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO),
        .gpio_cfg = {.mclk = GPIO_NUM_4, .bclk = GPIO_NUM_5, .ws = GPIO_NUM_7, .dout = I2S_GPIO_UNUSED, .din = GPIO_NUM_6,
                     .invert_flags = {.mclk_inv = false, .bclk_inv = false, .ws_inv = false}},
    };
    standard.clk_cfg.mclk_multiple = I2S_MCLK_MULTIPLE_256;
    if (i2s_new_channel(&channel, nullptr, &rx) != ESP_OK || i2s_channel_init_std_mode(rx, &standard) != ESP_OK ||
        i2s_channel_enable(rx) != ESP_OK) {
      failed = true;
      Serial.println("#ear: no I2S");
      return;
    }
    if (!startCodec()) {
      failed = true;
      Serial.println("#ear: the codec did not answer");
      return;
    }
    xTaskCreatePinnedToCore(listen, "ear", 4096, nullptr, 1, nullptr, 0);
    started = powered = true;
    Serial.println("#ear: listening");
  }
  listening = wanted && started && powered;
  int8_t g = gainWanted;
  if (started && g != gain) {
    put(0x16, g);
    gain = g;
  }
}

// For the meter in the top bar: how loud since the last call, 0 to 5 steps of 9 dB from -54 dB below full scale
// (5: -18 dB, near where the gain steps down). -1 when not listening. UNTESTED with a live band: the steps are a guess.
inline int level() {
  if (!listening) return loudest = 0, -1;
  int dB = loudest.exchange(0) / 2 - 120, steps = 0;
  for (int at = -54; at <= -18 && dB >= at; at += 9) steps++;
  return steps;
}

// The lines waiting to go to HouseLights, taken.
inline String take() {
  std::lock_guard<std::mutex> hold(outLock);
  String lines = out;
  out = "";
  return lines;
}

}  // namespace ear
#endif
