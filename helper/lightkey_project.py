"""Makes the panel's buttons from the project that is open in Lightkey, so nobody has to list them by hand.

Lightkey does not say which project is open, so this looks: a project file Lightkey has open, else the one used or saved last.
The file is only read, never changed. Used when config.json says  "buttons": "lightkey".
"""
import plistlib
import re
import subprocess
import unicodedata
from datetime import datetime, timezone
from pathlib import Path

ENDING = ".lightkeyproj"
UID = plistlib.UID
# What a cue is called, in English and Spanish, and the picture that goes with it. The first that fits wins.
PICTURES = [
    ("blackout", "black ?out|apag|oscur"), ("door", "walk ?in|welcome|entrada|bienven|pre.?service"),
    ("people", "walk ?out|dismiss|salida|despedida"), ("bulb", "house|sala|all lights|todas"),
    ("book", "sermon|message|preach|scripture|bibl|mensaje|predica|lectura"), ("pray", "pray|prayer|oracion|communion|comunion"),
    ("video", "video|movie|pelicula"), ("theater", "scene|escena|drama|play|teatro"), ("star", "angel|star|estrella|christmas|navidad"),
    ("home", "manger|pesebre"), ("mic", "solo|speak|announce|anuncio|pastor"),
    ("music", "worship|song|music|band|canto|cancion|alabanza|adoracion|choir|coro"), ("sun", "bright|day|sun|full"), ("play", "start|inicio"),
]
COLORS = {"red": "red", "orange": "orange", "yellow": "#FFD23D", "green": "green", "mint": "teal", "teal": "teal", "turquoise": "teal",
          "cyan": "#35B8E8", "blue": "blue", "indigo": "#6E6BFF", "purple": "purple", "pink": "pink", "magenta": "pink", "brown": "#B07A4A"}


class ProjectError(Exception):
    pass


def plain(text):
    return "".join(c for c in unicodedata.normalize("NFD", text.lower()) if not unicodedata.combining(c))


def address(name):
    """A cue's name as Lightkey wants it in an OSC address: _ for a space, ? for what OSC keeps for itself."""
    return re.sub(r"[#*,/?\[\]{}]", "?", re.sub(r"\s", "_", name))


def touching(a, b):
    """Whether two buttons share a piece of border: Lightkey then lets only one of them be on."""
    (ax, ay, aw, ah), (bx, by, bw, bh) = a, b
    across = min(ax + aw, bx + bw) - max(ax, bx)
    down = min(ay + ah, by + bh) - max(ay, by)
    return (abs(across) < 0.5 and down > 1) or (abs(down) < 0.5 and across > 1)


def read_page(path):
    """(page name, [(cue name, color name, (x, y, width, height)), ...]) of the Live page that shows, in reading order."""
    try:
        with open(path, "rb") as f:
            data = plistlib.load(f)
        objects, top = data["$objects"], data["$top"]

        def get(value):
            value = objects[value.data] if isinstance(value, UID) else value
            return None if value == "$null" else value

        pages = [get(p) for p in get(top["livePanels"])["NS.objects"]]
        page = get(top.get("selectedLivePanel")) or (pages[0] if pages else None)
        if page is None:
            return "", []
        found = []
        for item in (get(i) for i in get(page["items"])["NS.objects"]):
            cue = get(item.get("cue")) if get(item["$class"])["$classname"] == "LXCpanButton" else None
            name = get(cue.get("name")) if isinstance(cue, dict) else None
            if isinstance(name, str) and name.strip():
                rect = tuple(float(n) for n in re.findall(r"-?[\d.]+", get(item["rect"])))
                if len(rect) == 4:
                    found.append((name.strip(), get(item.get("colorName")) or "", rect))
    except PermissionError:
        raise ProjectError("macOS does not let the helper read it: allow Python under System Settings > Privacy & Security > Files and Folders")
    except OSError as e:
        raise ProjectError(str(e))
    except Exception as e:  # noqa: BLE001  a file half saved, or from a version that keeps things elsewhere
        raise ProjectError(f"its Live page could not be read ({type(e).__name__}: {e})")
    return get(page.get("name")) or "", sorted(found, key=lambda b: (round(b[2][1] / 10), b[2][0]))


def buttons_from(cues, leave_out=(), most=12):
    """The "buttons" of config.json for these cues, and the names of those there was no room for."""
    skip = {plain(name.strip()) for name in leave_out}
    kept, names = [], set()
    for cue in cues:  # two buttons for one name are one address in OSC
        if plain(cue[0]) not in skip and cue[0] not in names:
            names.add(cue[0])
            kept.append(cue)
    # Buttons that touch, directly or through others, are one group.
    group = list(range(len(cues)))
    for i, a in enumerate(cues):
        for j, b in enumerate(cues[:i]):
            if group[i] != group[j] and touching(a[2], b[2]):
                old = group[i]
                group = [group[j] if g == old else g for g in group]
    made, ids = [], set()
    for name, color, rect in kept[:most]:
        base = re.sub(r"[^a-z0-9]+", "_", plain(name)).strip("_")[:20] or "cue"
        ident = next(i for i in [base] + [f"{base}_{n}" for n in range(2, 99)] if i not in ids)
        ids.add(ident)
        words = plain(name)
        icon = next((icon for icon, pattern in PICTURES if re.search(pattern, words)), "spotlight")
        button = {"id": ident, "label": re.sub(r"\s+", " ", name)[:40], "icon": icon,
                  "color": "red" if icon == "blackout" else COLORS.get(color.lower(), "grey"),
                  "send": f"/live/selected/cue/{address(name)}/activate"}
        mine = group[cues.index((name, color, rect))]
        if group.count(mine) > 1:
            button["group"] = f"g{mine}"
        else:  # on its own it stays on until it is tapped again
            button["send_off"] = f"/live/selected/cue/{address(name)}/deactivate"
        made.append(button)
    return made, [name for name, _, _ in kept[most:]]


def run(*command):
    try:
        return subprocess.run(command, capture_output=True, text=True, timeout=10).stdout
    except (OSError, subprocess.TimeoutExpired, UnicodeDecodeError):
        return ""


def used(path):
    """When a project was last opened or saved, in seconds."""
    try:
        when = path.stat().st_mtime
    except OSError:
        return 0.0
    try:
        opened = run("/usr/bin/mdls", "-raw", "-name", "kMDItemLastUsedDate", str(path)).strip()
        when = max(when, datetime.strptime(opened, "%Y-%m-%d %H:%M:%S %z").astimezone(timezone.utc).timestamp())
    except ValueError:
        pass  # never opened, as far as macOS knows
    return when


def find_project():
    """The project most likely open in Lightkey, or None."""
    for pid in run("/usr/bin/pgrep", "-x", "Lightkey").split():
        for line in run("/usr/sbin/lsof", "-Fn", "-p", pid).splitlines():
            if line.startswith("n/") and line.endswith(ENDING):
                return Path(line[1:])
    found = [Path(p) for p in run("/usr/bin/mdfind", f'kMDItemFSName == "*{ENDING}"').splitlines()]
    found = [p for p in found if p.is_file() and not any(part in (".Trash", "Backups.backupdb") for part in p.parts)]
    return max(found, key=used, default=None)
