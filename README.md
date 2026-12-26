# Touch Panel for Lightkey

A small touch screen with big buttons that runs [Lightkey](https://lightkeyapp.com) from the wall, the sound booth or a
music stand. Tap **Walk-in**, **Worship** or **Blackout** and Lightkey changes the lights while ProPresenter (or anything
else) stays in front on the Mac. Made for church volunteers who need a few clear buttons, not a lighting console.

![The 4-inch panel](pictures/screens-4inch.png)

It works with a USB cable, or **over Wi-Fi** (new, UNTESTED with a real panel yet). Lightkey is a trademark of Monospace
GmbH; this project is independent and not affiliated with them. Lightkey listens to OSC, so the panel works with any
other app that does too.

## What you need

- One of these boards (no soldering; HouseLights' panel program runs on all three):

  | | 4" | 2.8" | 2.4" |
  |---|---|---|---|
  | Look for | **ES3C40P** (LCDwiki), ESP32-S3 | **ESP32-2432S028R**, the "Cheap Yellow Display" | **ESP32-2432S024R** |
  | Screen | 480 x 320, light touch | 320 x 240, press firmly | 320 x 240, press firmly |
  | Cable | USB-C that carries data | **USB-A to USB-C** that carries data | **USB-A to USB-C** that carries data |
  | Good for | the sound booth, a desk, a wall | a small wall panel | a small wall panel |

  A charge-only cable is the most common reason a panel does not show up: try another cable first.
- A Mac with Lightkey, and Python 3 (from [python.org](https://www.python.org/downloads/macos/) if the Mac has none).

## 1. Put the program on the panel

Plug the panel into the Mac, then in Terminal, in this folder:

```bash
bash flash.sh
```

It finds the board by itself and takes about a minute; the first time it also fetches the flashing tool (needs internet).
For the 2.4" board add `--2.4`. A 2.8" with a garbled picture is from a batch with another display chip: run it again
with `--ili9341`.

## 2. Install the helper

The helper is a small program with no window that starts at login and passes the panel's taps to Lightkey.

```bash
bash helper/install.sh
```

Your buttons live in `~/Library/Application Support/LightkeyPanel/config.json`; edits reach the panel within a second
or two. `bash helper/uninstall.sh` stops it and keeps your buttons (`--all` removes them too).

## 3. Turn on OSC in Lightkey

**Lightkey › Settings › External Control**: tick **Enable OSC**. The helper sends to port 21600 on this Mac, Lightkey's
own.

## 4. Choose your buttons

The panel starts with **Blackout** and **Panic**, which do nothing until you give them a message. Copy
`helper/config.example.json` over the installed `config.json` for a ready-made set (Walk-in, Worship, Sermon, house
lights and Blackout), or write your own. Add `"language": "es"` for the panel's own words in Spanish (**Toca otra vez**,
**Ajustes**, the PIN pad; panel program 37 or later; your button names stay as you write them). Up to 12 buttons:

```json
{ "id": "worship", "label": "Worship", "icon": "music", "color": "purple", "group": "look",
  "send": "/live/selected/cue/Worship/activate" }
```

- **send** is the OSC message, written the way Lightkey's manual writes it. A cue's name goes in with `_` for a space
  (`Walk_in`). Several messages go in a list: `"send": ["/live/…/deactivate", "/live/…/deactivate"]`.
- **send_off** makes an on/off button: the second tap sends it (Blackout: `"/output/master 0"`, then `"/output/master 1"`).
- **group**: buttons in the same group light one at a time, like a set of looks.
- **icon** and **color**: `python3 helper/helper.py --check` lists what each button sends and explains any mistake.

Try a button without the panel: `python3 helper/helper.py --send worship`, then look in Lightkey's
**Window › External Control Log**.

## 5. Over Wi-Fi (UNTESTED with a real panel)

1. Choose a PIN of 4 to 8 digits (not an easy one like 1234) and add it to `config.json`:
   `"wifi": {"pin": "your PIN"}`. The helper then listens for panels on port 7702.
2. With the panel plugged in by USB, run `python3 ~/Library/Application\ Support/LightkeyPanel/helper.py --wifi` and
   type the network's name and password (the panels use **2.4 GHz** Wi-Fi). The password goes to the panel over the
   cable and is not kept on the Mac.
3. When the panel's top bar says **Wi-Fi**, unplug it: it carries on over Wi-Fi. Give the Mac a fixed (reserved)
   address in the router, so the panels keep finding it.

`--wifi-off` makes a plugged-in panel forget the network. Anyone with the PIN on the same network can press the
buttons; after five wrong PINs a device waits a minute.

## The top of the screen

| You see | It means |
|---|---|
| **Ready** | Connected by USB; the helper and Lightkey are both there. |
| **Wi-Fi** | Connected over Wi-Fi; the helper and Lightkey are both there. |
| **Not listening** | The helper is there but Lightkey is not: open Lightkey, or turn on its OSC setting. |
| **Offline** | The cable is out, the panel is off the Wi-Fi, or the helper is not running. |

A tap shows a check mark when the message has gone to Lightkey, and **Not sent** in red when it has not. The panel
cannot ask Lightkey what is on, so a change made in Lightkey itself does not show here.

## For developers

- `firmware/` is the panel program (PlatformIO; `bash flash.sh --build` builds and flashes it). It is the same program
  as HouseLights' panels, so both apps can use the same boards.
- `helper/helper.py` speaks to panels over USB (lines such as `BTN:<id>`, `ACK:<id>`, `LAYOUT…END:<hash>`; see the top
  of `firmware/src/main.cpp`) and over Wi-Fi (`GET /api/panel`, `POST /api/panel/press`, with the PIN in `X-PIN`).
- `python3 tests/test_panel.py` runs the helper against a pretend panel and a pretend Lightkey.

## Licence

Copyright (C) 2026 Sam Okun. Free software under the GNU General Public License, version 3 or (at your option) any
later version (GPL-3.0-or-later): see [LICENSE](LICENSE). Anyone may use, share and change it; anyone who passes on a
copy must pass it on under the same licence, with its full source. The name "Touch Panel for Lightkey" and the
HouseLights logo belong to Sam Okun: a changed copy must use another name. The pieces it is built from are listed in
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
Part of [HouseLights](https://houselights.theokun.com/), a free lighting app for church services.
