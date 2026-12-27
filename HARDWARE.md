# The two boards

Everything here is verified on these exact boards unless marked otherwise. Pins are in `firmware/include/board.h`.

| | 2.8" panel | 4" panel |
|---|---|---|
| Board | ESP32-2432S028R, "Cheap Yellow Display" | LCDwiki ES3C40P |
| Chip | ESP32-D0WD-V3, 4 MB flash, no PSRAM | ESP32-S3, 16 MB flash, 8 MB PSRAM |
| Screen | 320x240, ST7789 (not inverted, not swapped) | 480x320, ST7796S (inverted: it is an IPS panel) |
| Touch | XPT2046, resistive: press firmly, a fingernail works | FT6336U, capacitive: a light touch, no gloves |
| USB | CH340 chip, id 1A86:7523, `/dev/cu.usbserial-…` or `wchusbserial…` | In the chip, id 303A:1001, `/dev/cu.usbmodem…` |
| Cable | **USB-A to USB-C only.** It lacks the parts a C-to-C cable needs. | USB-C (used here with the cable it is on) |
| Flash speed | **115200 only**; faster fails | 921600 |
| Program | `prebuilt/cyd28.bin` | `prebuilt/es3c40p.bin` |

Both programs are complete images, written at address 0.

## 2.8" (ESP32-2432S028R)
- Display on HSPI: SCK 14, MOSI 13, MISO 12, CS 15, DC 2, no reset pin. Backlight 21. 40 MHz.
- Touch on its own SPI: CLK 25, MOSI 32, MISO 39, CS 33, IRQ 36. Through LovyanGFX its raw axes are swapped: raw y goes
  left to right (343 to 3795), raw x top to bottom (380 to 3698).
- RGB light on the back: 4, 16, 17 (on when low; kept off). SD slot: CS 5, SCK 18, MISO 19, MOSI 23 (not used).
- Some batches have an ILI9341 display chip. This one does not. For a garbled picture: `bash flash.sh --ili9341`.

## 4" (ES3C40P)
- Display on SPI2: SCK 12, MOSI 11, MISO 13, CS 10, DC 46, no reset pin. Backlight 45. 80 MHz.
- Touch on I2C: SDA 16, SCL 15, address 0x38, reset 18, interrupt 17 (not used). It reports portrait; landscape is
  x = raw y, y = 319 - raw x. Writing 0 to register 0x86 keeps it responsive.
- Speaker amplifier enable on 1 (on when low). Kept **off**, so this panel can never make a sound.
- RGB light on 42 (kept off). The SD slot, microphone and battery input are not used.
- Arduino settings that matter: `qio_opi` memory, USB CDC on boot, USB mode 1.

## Good to know
- Opening or closing the serial port can restart a panel. It is back in about 2 seconds. That is normal.
- A panel remembers its last buttons in its own flash (NVS, "panel" / "layout") and shows them without the Mac.
- If a board will not flash: hold BOOT, tap RESET, release BOOT, and run flash.sh again.
- Taps in the wrong place on the 2.8": quit LightUsher (or whatever else uses the port), watch the port with
  `screen /dev/cu.usbserial-… 115200`, and tap near each edge. Every tap prints `#touch across=… down=…`. Put the edge
  values into `TOUCH_LEFT/RIGHT/TOP/BOTTOM` in `board.h` and build.
- The boards hold no Wi-Fi password and use no radio in the normal program.
