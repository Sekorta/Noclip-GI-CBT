#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Single safe teleport for Genshin CBT 1.3.

Important: in this build `goto` is NOT instant even inside the same scene.
The server always runs a full enter-scene (BeginEnterScene -> 10-20 s of
loading screen) and spawns the avatar exactly at the requested Y.  Spawning
high in the air and falling = fall damage = death, and a death while the
scene is still loading starts another enter-scene: that is what caused the
"scene keeps reloading" loop with the old fly.py.

So this tool does one teleport at a time:
  * holds Space for the whole load, so the glider opens the moment the
    avatar appears in the air (no fall damage),
  * waits for the server to confirm `enterEnter succ` before returning,
  * reports whether you died or not.

Usage:
    python tel.py 2400 236 -800        # teleport to X Y Z
    python tel.py 2400 236 -800 --no-glide
    python tel.py --where              # print the last position we know of

Tip: pick a Y that is 5-30 m above the ground you are aiming at.  With the
glider you land softly; if you spawn inside geometry, add 10-15 m.

Two quirks of this server (both cost me a lot of debugging):
  * coordinates must be integers - "goto 1.5 2 3" is dropped with no log at all;
  * a target closer than ~20 m is ignored (the server keeps the enter-scene
    for real moves only), so tiny hops do nothing.  This is why a
    "fly by spamming goto" is impossible on this build.
"""
import os
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import rescue as R
import fastgm as F

LOG = os.environ.get("GS_LOG") or os.path.normpath(
    os.path.join(HERE, "..", "..", "cb2test_live", "server", "gameserver", "log", "gameserver.log")
)
SHOT = os.path.join(os.environ.get("TEMP", HERE), "tel_last.png")


def log_size():
    try:
        return os.path.getsize(LOG)
    except OSError:
        return 0


def new_text(offset):
    try:
        with open(LOG, "rb") as f:
            f.seek(offset)
            return f.read().decode("utf-8", "replace")
    except OSError:
        return ""


def wait_enter(offset, timeout=60.0, first=8.0):
    """Wait for the enter-scene handshake after our command.

    Returns (ok, died, waited_seconds, accepted).  `accepted` becomes True once
    the server logs BeginEnterScene - a float coordinate or an unknown command
    is dropped silently, so this is the earliest proof of delivery.
    """
    t0 = time.time()
    buf = ""
    accepted = False
    while time.time() - t0 < timeout:
        buf += new_text(offset)
        if "BeginEnterScene" in buf:
            accepted = True
        if "enterEnter succ" in buf:
            return True, "rebornTeam succed" in buf, time.time() - t0, True
        if "rebornTeam succed" in buf:
            return False, True, time.time() - t0, accepted or True
        if not accepted and time.time() - t0 > first:
            return False, False, time.time() - t0, False
        time.sleep(0.3)
    return False, "rebornTeam succed" in buf, time.time() - t0, accepted


def snap(tag=""):
    h = R.find_hwnd()
    if not h:
        return None
    x, y, w, hh = R.window_rect(h)
    b = R.grab(x, y, w, hh)
    try:
        from PIL import Image
        im = Image.frombuffer("RGBA", (w, hh), b, "raw", "BGRA", 0, 1).convert("RGB")
        im.save(SHOT)
        return SHOT
    except Exception:
        return None


def main(argv):
    if not argv or argv[0] in ("-h", "--help"):
        print(__doc__)
        return 0
    if argv[0] in ("--where", "where"):
        st = os.path.join(HERE, "fly.json")
        if os.path.exists(st):
            print("last known (may be stale):")
            print(open(st, encoding="utf-8").read())
        return 0

    try:
        x, y, z = (float(v) for v in argv[:3])
    except ValueError:
        print("usage: tel.py X Y Z [--no-glide]")
        return 2

    glide = "--no-glide" not in argv
    # NB: this server parses goto coordinates as integers.  "goto 1.5 2 3"
    # is dropped without a single log line - that is what made the old
    # fly.py look like it did nothing while the scene kept reloading.
    cmd = "goto %d %d %d" % (round(x), round(y), round(z))

    hwnd = R.find_hwnd()
    if not hwnd:
        print("Genshin window not found")
        return 1
    if not R.focus(hwnd):
        print("could not focus the game window")
        return 1

    off = log_size()
    print("teleporting to X=%.1f Y=%.1f Z=%.1f  (one full load, ~15 s)" % (x, y, z))

    try:
        # The console must be opened with no keys held: holding Space makes the
        # console hotkey unreliable, so the glide starts right after the command.
        ok = F.send(hwnd, cmd)
        if not ok:
            print("GM console did not accept the command")
            return 1
        if glide:
            R.hold(0x20, True)          # Space down: glider opens on spawn

        done, died, waited, accepted = wait_enter(off)
        if glide:
            time.sleep(2.2)             # glider must be open before we let go
            R.hold(0x20, False)
    finally:
        if glide:
            R.hold(0x20, False)

    if not accepted:
        print("the server did not start the teleport (command dropped).")
        print("this build ignores `goto` targets closer than ~20 m and any")
        print("non-integer coordinate.  Nothing changed - pick a farther point.")
        return 4
    if died:
        print("!! you died on arrival (fall damage). Use a lower Y or keep the glide on.")
    elif done:
        print("arrived in %.1f s" % waited)
    else:
        print("no confirmation from the server after %.0f s - check the screen" % waited)

    time.sleep(1.5)                     # let the world finish streaming in

    shot = snap("last")
    if shot:
        print("screenshot: " + shot)
    return 0 if done and not died else 3


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
