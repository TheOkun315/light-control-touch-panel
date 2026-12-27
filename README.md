# Light Control Touch Panel

A small touch screen with big buttons that runs your house and stage light control software from the wall, the sound booth
or a music stand. Tap **Walk-in**, **Worship** or **Blackout** and the lights change while ProPresenter (or anything else)
stays in front on the Mac. Made for church volunteers who need a few clear buttons, not a lighting console.

**Designed for [LightUsher](https://lightusher.com/), and also works with Lightkey,** and should work with other lighting apps that take
OSC messages. That is why a panel shows the LightUsher logo for a moment when it starts, whichever app it is used with.

![The 4-inch panel](pictures/screens-4inch.png)

## Which apps it works with

| App on the Mac | How the panel connects | USB | Wi-Fi |
|---|---|---|---|
| [LightUsher](https://lightusher.com/) | straight to the app, which also fills the buttons; no helper | yes | yes |
| [Lightkey](https://lightkeyapp.com) | through the small helper in this project | yes | built, UNTESTED with a real panel |
| Other apps that take OSC messages on this Mac | through the helper; you write each button's message | UNTESTED | UNTESTED |

**What updates by itself:** with LightUsher, the buttons and which scene is on. With Lightkey, the buttons can follow the project
that you choose in the app (step 2), but not which cue is on: the panel lights up the
button that was last tapped on a panel. With other apps, nothing: you write the list of buttons.

All use the same panel program, so a panel can move from one app to another without being flashed again. Only one app at a
time can have a USB panel. With the helper and LightUsher on the same Mac, LightUsher (0.85.0 or later) stops the helper
while it is open and starts it again when it quits.

This project was called Touch Panel for Lightkey until 27 December 2026. The steps below are for Lightkey; for LightUsher you
need only step 1, or its own **Remote** screen. For another app, set `lightkey_port` in `config.json` to the port it listens
on (the setting kept its first name) and write its OSC messages in step 4. Lightkey is a trademark of Monospace GmbH; this
project is independent and not affiliated with them.

## What you need

- One of these boards (no soldering; the same panel program runs on all three). Buy these exact boards: others with the
  same chip may have a different screen or touch.

  | | 4" | 2.8" | 2.4" |
  |---|---|---|---|
  | Look for | **ES3C40P** (LCDwiki), ESP32-S3 | **ESP32-2432S028R**, the "Cheap Yellow Display" | **ESP32-2432S024R** |
  | Screen | 480 x 320, light touch | 320 x 240, press firmly | 320 x 240, press firmly |
  | Cable | USB-C that carries data | **USB-A to USB-C** that carries data | **USB-A to USB-C** that carries data |
  | Good for | the sound booth, a desk, a wall | a small wall panel | a small wall panel |
  | Where to buy | [Amazon](https://www.amazon.com/dp/B0H9S4LQKG) | [Amazon](https://www.amazon.com/gp/product/B0CLR7MQ91) | search for ESP32-2432S024R |

  A charge-only cable is the most common reason a panel does not show up: try another cable first.
- A Mac with one of the apps above, and Python 3 (from [python.org](https://www.python.org/downloads/macos/) if the Mac has none).

## 1. Put the program on the panel

Plug the panel into the Mac, then in Terminal, in this folder:

```bash
bash flash.sh
```

It finds the board by itself and takes about a minute; the first time it also fetches the flashing tool (needs internet).
For the 2.4" board add `--2.4`. A 2.8" with a garbled picture is from a batch with another display chip: run it again
with `--ili9341`.

## 2. The app, or the helper without a window

**The app (new; first used with a real Lightkey on 27 December 2026):** opened beside Lightkey when you use the panels, closed the rest of the time.

```bash
bash app/install.sh
```

It puts **Light Control Touch Panel** in Applications (macOS 13 or later, Apple and Intel). Open it, choose the project that is open in
Lightkey, or one from the list of recent ones, and the panel's buttons are the cues on that project's Live page. They follow the project
when it is saved. Closing the window leaves the panels working; quitting the app stops them. If the helper below was installed, the app
takes its place and keeps its settings. While LightUsher is open the app lets it have the panels.

**The helper without a window** starts at login and is always there:

```bash
bash helper/install.sh --lightkey
```

With `--lightkey` the buttons are the cue buttons on the Live page of the project that is open in Lightkey, in the same order and with
their colors, and they change when you open another project or change the page. Without it, you write the list yourself (step 4).

Your buttons live in `~/Library/Application Support/LightkeyPanel/config.json`; edits reach the panel within a second
or two. `bash helper/uninstall.sh` stops it and keeps your buttons (`--all` removes them too).

## 3. Turn on OSC in Lightkey

**Lightkey › Settings › External Control**: tick **Enable OSC**. The helper sends to port 21600 on this Mac, Lightkey's
own.

Also in Lightkey, set up the Live view:

- The example buttons expect cues named (capital letters matter) `House Full`, `House 50`, `Walk-in`, `Worship`,
  `Sermon`. Or keep your own names and change the buttons instead.
- **Attach the buttons that replace each other.** Drag House Full and House 50 together until their borders touch. Do the
  same with Walk-in, Worship and Sermon, and give each group the same fade time. Only one button in an attached group can
  be on, so tapping Worship turns Walk-in off. Without this, the cues pile up.

## 4. Choose your buttons

**From Lightkey, by themselves.** `"buttons": "lightkey"` in `config.json` (the app and `install.sh --lightkey` write it there):

- The helper only reads the project file. A change in Lightkey reaches the panel a few seconds after Lightkey has **saved** the project.
- Buttons that touch in Lightkey replace each other. One that stands alone goes on with the first tap and off with the second.
- The panel holds 12. With more cues, name some to leave out: `"leave_out": ["Start", "Fog"]`. The log names those without room.
- Lightkey does not say which project is open. In the app you choose it; the helper without a window takes the one Lightkey has open, else the one opened or saved last. If it picks
  the wrong one, give the file: `"lightkey_project": "~/Documents/Weekly.lightkeyproj"`.
- `python3 "$HOME/Library/Application Support/LightkeyPanel/helper.py" --check` says which project it uses. If macOS asks whether
  Python may read a folder, allow it.

**Or your own list,** with your own names, icons and messages:

The panel starts with **Blackout** and **Panic** (ids `blackout` and `panic`), which do nothing until you give them a
message. There is no tap-twice confirmation: a button acts on the first tap. Copy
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

Names, order, icons, colors and what they do are all in that one file. No flashing and no restart: save it, and the
panels change within a second or two. In Terminal:

```bash
open -e "$HOME/Library/Application Support/LightkeyPanel/config.json"
```

- **Let Lightkey write the message for you:** Control-click the cue or preset in Lightkey, choose **External Control >
  Copy OSC Address**, and paste it between the quotes.
  - `selected` means the Live page that is showing. If you switch pages during a service, put the page's name there
    instead, for example `/live/Main_Page/cue/Worship/activate`.
  - A number at the end is the fade time in seconds: `/live/selected/cue/Worship/activate 3`.
  - A preset: `/palette/Group_Name/Preset_Name/activate`. The Master Dimmer at 40%: `/output/master 0.4`.
- **label** is the name on the screen. About 10 letters fit on one line.
- **icon** is a name from the picture below. **color** is amber, orange, red, pink, purple, blue, teal, green, grey or
  white, or a code like `#FF8800`.
- **id** must be different for every button: small letters, numbers and `_`.
- There can be up to 12 buttons. Every line except the last ends with a comma.
- At the top of the file, `title` is the text in the corner, `brightness` goes from 1 to 100, and `upside_down` can be
  `true` if the cable should come out of the other side.

The button that stays lit is the last one pressed in its group. The panel cannot ask Lightkey what is really on. If a
cue's name is wrong, Lightkey ignores the message: try every button once after setting up, with
**Window > External Control Log** open (click **OSC**; it only records while open).

**Blackout** as in the example is on/off. It pulls Lightkey's Master Dimmer to 0, and the top bar turns red until you tap
it again, which puts the Master Dimmer at 100%. Other buttons still work during a blackout, but you will not see them
until you undo it.

**On the panel itself:** swipe up from the bottom of the screen, or hold the top bar for a second, for a menu that shows
the connection and Wi-Fi, with **Settings**. There each panel can be set to **Landscape** (on a desk) or **Portrait** (on a
wall, with the 4" board's USB port at the bottom), and **Upside down**, and can be given a 4-digit **PIN lock**.

![Icons](pictures/icons.png)

If you made a typing mistake, the panels keep the last good version and the helper's log says what is wrong. To check the
installed file and see every button:

```bash
python3 "$HOME/Library/Application Support/LightkeyPanel/helper.py" --check
```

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

## If something is wrong

| What you see | What to do |
|---|---|
| Screen stays dark | Use a USB-A to USB-C cable, or a different charger or port. |
| "Offline" or "No connection to the Mac" | Unplug and replug the cable. Try another cable: charge-only ones look the same. Run `helper/install.sh` again. |
| "Not listening" or "Lightkey is not open", but it is | Lightkey > Settings > External Control > Enable OSC. The port must be 21600. |
| "Nothing assigned yet" | That button's `send` is empty in `config.json`. |
| "Sent", but the lights do not change | Look in the External Control Log. Usually the cue's name is different, or another Live page is showing. Also check that Blackout is off. |
| Blackout needs two taps | Someone moved the Master Dimmer in Lightkey, so the panel's idea of it was out of date. |
| Garbled or frozen screen | Unplug it and plug it back in. If it stays, plug in only that panel and run `bash flash.sh`. |
| Taps land in the wrong place | See HARDWARE.md, "Good to know". |

The helper's log (what was pressed, and every problem):

```bash
open "$HOME/Library/Logs/LightkeyPanel/helper.log"
```

## Wi-Fi backup (not tested on real hardware)

Off, and not in the ready-made programs. With it, a panel sends straight to Lightkey over Wi-Fi whenever the helper is
not answering. Copy `firmware/include/wifi_secrets.example.h` to `wifi_secrets.h`, fill in the Wi-Fi and the Mac's
address, and run `bash flash.sh --wifi`. "Sent" cannot be confirmed in this mode, and the panel then contains the Wi-Fi
password.

## For developers

- `firmware/` is the panel program (PlatformIO; `bash flash.sh --build` builds and flashes it). Start with [HARDWARE.md](HARDWARE.md).
- `helper/helper.py` speaks to panels over USB (lines such as `BTN:<id>`, `ACK:<id>`, `LAYOUT…END:<hash>`; see the top
  of `firmware/src/main.cpp`) and over Wi-Fi (`GET /api/panel`, `POST /api/panel/press`, with the PIN in `X-PIN`).
- `app/` is the Mac app around the helper: one Swift file; `bash app/build.sh` makes `LightControlTouchPanel.zip`.
- `python3 tests/test_panel.py` runs the helper against a pretend panel and a pretend Lightkey.
- `python3 helper/fake_lightkey.py` prints incoming OSC when Lightkey is not installed.
- `firmware/preview/render.sh` draws the real screens on the Mac. `firmware/tools/make_fonts.py` makes the fonts and
  icons; add new icon names to `ICONS` in `helper.py` too.
- OSC addresses are from the Lightkey User Guide (December 2026 edition), chapter External control, pages 306-319.

## Licence

Copyright (C) 2026 Sam Okun. Free software under the GNU General Public License, version 3 or (at your option) any
later version (GPL-3.0-or-later): see [LICENSE](LICENSE). Anyone may use, share and change it; anyone who passes on a
copy must pass it on under the same licence, with its full source. The name "Light Control Touch Panel" and the
LightUsher logo belong to Sam Okun: a changed copy must use another name. The pieces it is built from are listed in
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
