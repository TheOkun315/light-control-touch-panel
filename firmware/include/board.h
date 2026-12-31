// Board profiles. E32R40T is vendor-documented, pending real-board validation; see HARDWARE.md.
#pragma once
#include <Arduino.h>
#define LGFX_USE_V1
#include <LovyanGFX.hpp>

#if defined(BOARD_CYD28)  // ------------------------------------------ 2.8" ESP32-2432S028R, 320x240, resistive touch
// Also the 2.4" ESP32-2432S024R (BOARD_CYD24): the same chip, ST7789 display, screen size and display pins, but its
// backlight on pin 27, the touch chip on the display's own SPI bus, and touch axes not swapped. Probed on real
// 2.4" boards (Oct 2026); the pins agree with rzeldent/platformio-espressif32-sunton.
#if defined(BOARD_CYD24)
#define BOARD_NAME "cyd24"
#elif defined(DISPLAY_ILI9341)
#define BOARD_NAME "cyd28-ili9341"  // so an update over USB picks the program for the same display chip
#else
#define BOARD_NAME "cyd28"
#endif
static const int SCREEN_W = 320, SCREEN_H = 240;

// Set these to 1 with a build flag if a different batch shows a photo negative, or red and blue swapped.
#ifndef DISPLAY_INVERT
#define DISPLAY_INVERT 0
#endif
#ifndef DISPLAY_SWAP_RED_BLUE
#define DISPLAY_SWAP_RED_BLUE 0
#endif
// Raw touch readings at the screen's edges, measured on two boards of each model.
#ifdef BOARD_CYD24
static const int TOUCH_LEFT = 400, TOUCH_RIGHT = 3640, TOUCH_TOP = 500, TOUCH_BOTTOM = 3600;
#else
static const int TOUCH_LEFT = 343, TOUCH_RIGHT = 3795, TOUCH_TOP = 380, TOUCH_BOTTOM = 3698;
// The 2.8" light sensor's raw reading (GPIO 34, 0 dB): 0 in Sam's lit room (measured 23 Dec on Booth right); the dark
// end is a typical figure, UNTESTED (cover the sensor and read the "#light" lines on USB to measure it).
static const int LIGHT_LIT = 20, LIGHT_DARK = 1000;
#endif

class Display : public lgfx::LGFX_Device {
#ifdef DISPLAY_ILI9341
  lgfx::Panel_ILI9341 panel;
#else
  lgfx::Panel_ST7789 panel;
#endif
  lgfx::Bus_SPI bus;
  lgfx::Touch_XPT2046 touch;
  lgfx::Light_PWM light;

 public:
  Display() {
    auto b = bus.config();
    b.spi_host = HSPI_HOST, b.spi_mode = 0, b.freq_write = 40000000, b.freq_read = 16000000;
    b.pin_sclk = 14, b.pin_mosi = 13, b.pin_miso = 12, b.pin_dc = 2;
    bus.config(b);
    panel.setBus(&bus);
    auto p = panel.config();
    p.pin_cs = 15, p.pin_rst = -1, p.panel_width = 240, p.panel_height = 320;
    p.readable = false, p.invert = DISPLAY_INVERT, p.rgb_order = DISPLAY_SWAP_RED_BLUE;
#ifdef BOARD_CYD24
    p.bus_shared = true;  // the touch chip uses the same bus
#endif
    panel.config(p);
    auto l = light.config();
#ifdef BOARD_CYD24
    l.pin_bl = 27, l.freq = 5000, l.pwm_channel = 7;
#else
    l.pin_bl = 21, l.freq = 5000, l.pwm_channel = 7;
#endif
    light.config(l);
    panel.setLight(&light);
    auto t = touch.config();
    t.x_min = 0, t.x_max = 4095, t.y_min = 0, t.y_max = 4095;  // raw; mapped in touchRead()
#ifdef BOARD_CYD24
    t.spi_host = HSPI_HOST, t.bus_shared = true, t.freq = 1000000;
    t.pin_sclk = 14, t.pin_mosi = 13, t.pin_miso = 12, t.pin_cs = 33, t.pin_int = 36;
#else
    t.spi_host = VSPI_HOST, t.bus_shared = false, t.freq = 1000000;
    t.pin_sclk = 25, t.pin_mosi = 32, t.pin_miso = 39, t.pin_cs = 33, t.pin_int = 36;
#endif
    touch.config(t);
    panel.setTouch(&touch);
    setPanel(&panel);
  }
};
static Display lcd;

static void boardBegin() {
  for (int pin : {4, 16, 17}) pinMode(pin, OUTPUT), digitalWrite(pin, HIGH);  // the RGB light on the back: off
#ifndef BOARD_CYD24
  analogSetPinAttenuation(34, ADC_0db);  // the light sensor: most sensitive range
#endif
  lcd.init();
}

// Screen position of a finger, before any upside-down turn. rawA/rawB are printed for calibration.
static bool touchRead(int &x, int &y, int &rawA, int &rawB) {
  lgfx::touch_point_t tp;
  if (lcd.getTouchRaw(&tp, 1) <= 0) return false;
#ifdef BOARD_CYD24
  rawA = tp.x, rawB = tp.y;  // the 2.4": raw x runs left to right, raw y top to bottom
#else
  rawA = tp.y, rawB = tp.x;  // LovyanGFX's raw axes are swapped here: raw y runs left to right, raw x top to bottom
#endif
  x = constrain(map(rawA, TOUCH_LEFT, TOUCH_RIGHT, 0, SCREEN_W - 1), 0, SCREEN_W - 1);
  y = constrain(map(rawB, TOUCH_TOP, TOUCH_BOTTOM, 0, SCREEN_H - 1), 0, SCREEN_H - 1);
  return true;
}

#elif defined(BOARD_E32R40T)  // -------------------------- LCDwiki E32R40T, ESP32-32E, 480x320, no PSRAM
#define BOARD_NAME "e32r40t"
static const int SCREEN_W = 480, SCREEN_H = 320;
// Pins: LCDwiki's E32R40T Arduino Demo Instructions, pp. 3-5 (links in HARDWARE.md).
// Colours as in the maker's own start-up list (lcdwiki.com/res/E32R40T/ST7796_Init.txt): not inverted, blue first. UNTESTED on a board.
#ifndef DISPLAY_INVERT
#define DISPLAY_INVERT 0
#endif
#ifndef DISPLAY_SWAP_RED_BLUE
#define DISPLAY_SWAP_RED_BLUE 0
#endif
// Worked out, not measured: look at all four corners on the first real board (TOUCHLOG:1).
// LCDwiki's rotation-1 example is {252,3653,243,3485,7}: offsets, spans, both axes reversed.
// LovyanGFX samples 0xD0 as y and 0x90 as x, opposite TFT_eSPI's raw field names.
static const int TOUCH_LEFT = 3905, TOUCH_RIGHT = 252, TOUCH_TOP = 3728, TOUCH_BOTTOM = 243;

class Display : public lgfx::LGFX_Device {
  lgfx::Panel_ST7796 panel;
  lgfx::Bus_SPI bus;
  lgfx::Touch_XPT2046 touch;
  lgfx::Light_PWM light;
 public:
  Display() {
    auto b = bus.config();
    b.spi_host = HSPI_HOST, b.spi_mode = 0, b.freq_write = 40000000, b.freq_read = 16000000;
    b.pin_sclk = 14, b.pin_mosi = 13, b.pin_miso = 12, b.pin_dc = 2;
    bus.config(b);
    panel.setBus(&bus);
    auto p = panel.config();
    p.pin_cs = 15, p.pin_rst = -1;  // LCD reset is wired to ESP32 EN, not a GPIO
    p.panel_width = 320, p.panel_height = 480;
    p.readable = false, p.invert = DISPLAY_INVERT, p.rgb_order = DISPLAY_SWAP_RED_BLUE, p.bus_shared = true;
    panel.config(p);
    auto l = light.config();
    l.pin_bl = 27, l.invert = false, l.freq = 5000, l.pwm_channel = 7;
    light.config(l);
    panel.setLight(&light);
    auto t = touch.config();
    t.x_min = 0, t.x_max = 4095, t.y_min = 0, t.y_max = 4095;
    t.spi_host = HSPI_HOST, t.bus_shared = true, t.freq = 1000000;
    t.pin_sclk = 14, t.pin_mosi = 13, t.pin_miso = 12, t.pin_cs = 33, t.pin_int = 36;
    touch.config(t);
    panel.setTouch(&touch);
    setPanel(&panel);
  }
};
static Display lcd;
static void boardBegin() {
  // Common-anode RGB (red is 22, NOT CYD28's 4); amplifier enable is active-low on 4.
  for (int pin : {22, 16, 17, 4, 5, 15, 33}) {
    digitalWrite(pin, HIGH);
    pinMode(pin, OUTPUT);
  }  // SD, display and touch chip selects start deselected; SD/audio are otherwise unused.
  lcd.init();
}
static bool touchRead(int &x, int &y, int &rawA, int &rawB) {
  lgfx::touch_point_t tp;
  if (lcd.getTouchRaw(&tp, 1) <= 0) return false;
  rawA = tp.x, rawB = tp.y;
  x = constrain(map(rawA, TOUCH_LEFT, TOUCH_RIGHT, 0, SCREEN_W - 1), 0, SCREEN_W - 1);
  y = constrain(map(rawB, TOUCH_TOP, TOUCH_BOTTOM, 0, SCREEN_H - 1), 0, SCREEN_H - 1);
  return true;
}

#elif defined(BOARD_ES3C40P)  // ------------------------------------- 4" ES3C40P (ESP32-S3), 480x320, capacitive touch
#include <Wire.h>
#define BOARD_NAME "es3c40p"
static const int SCREEN_W = 480, SCREEN_H = 320;

class Display : public lgfx::LGFX_Device {
  lgfx::Panel_ST7796 panel;
  lgfx::Bus_SPI bus;
  lgfx::Light_PWM light;

 public:
  Display() {
    auto b = bus.config();
    b.spi_host = SPI2_HOST, b.spi_mode = 0, b.freq_write = 80000000, b.freq_read = 16000000;
    b.pin_sclk = 12, b.pin_mosi = 11, b.pin_miso = 13, b.pin_dc = 46, b.dma_channel = SPI_DMA_CH_AUTO;
    bus.config(b);
    panel.setBus(&bus);
    auto p = panel.config();
    p.pin_cs = 10, p.pin_rst = -1, p.panel_width = 320, p.panel_height = 480;
    p.readable = true, p.invert = true, p.rgb_order = false, p.bus_shared = false;
    panel.config(p);
    auto l = light.config();
    l.pin_bl = 45, l.freq = 44100, l.pwm_channel = 7;
    light.config(l);
    panel.setLight(&light);
    setPanel(&panel);
  }
};
static Display lcd;

static void boardBegin() {
  pinMode(1, OUTPUT), digitalWrite(1, HIGH);  // the speaker amplifier (on when low): always off, this thing is silent
  rgbLedWrite(42, 0, 0, 0);                   // the light on the board: off
  lcd.init();
  Wire.begin(16, 15, 400000);  // FT6336U touch chip at 0x38, reset on 18
  pinMode(18, OUTPUT), digitalWrite(18, LOW), delay(10), digitalWrite(18, HIGH), delay(300);
  Wire.beginTransmission(0x38);  // stay in active scanning: the slow monitor mode makes taps laggy
  Wire.write(0x86), Wire.write(0x00);
  Wire.endTransmission();
}

static bool touchRead(int &x, int &y, int &rawA, int &rawB) {
  Wire.beginTransmission(0x38);
  Wire.write(0x02);
  if (Wire.endTransmission(false) != 0 || Wire.requestFrom(0x38, 5) != 5) return false;
  int count = Wire.read() & 0x0F;
  int xh = Wire.read(), xl = Wire.read(), yh = Wire.read(), yl = Wire.read();
  if (count == 0 || count > 2) return false;
  rawA = ((yh & 0x0F) << 8) | yl, rawB = ((xh & 0x0F) << 8) | xl;  // the chip reports portrait
  x = constrain(rawA, 0, SCREEN_W - 1);
  y = constrain(SCREEN_H - 1 - rawB, 0, SCREEN_H - 1);
  return true;
}

#else
#error "Pick a board: cyd28, cyd28-ili9341, cyd24, e32r40t or es3c40p"
#endif
