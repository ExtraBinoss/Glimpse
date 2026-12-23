"""Measure four GTK after-paint events with Mutter's private keyboard."""
import os
from pathlib import Path
import select
import statistics
import subprocess
import sys
import time

from gi.repository import Gio, GLib
from keyboard import Keyboard

assert os.environ["WAYLAND_DISPLAY"].startswith("glimpse-test-")
binary = Path(os.environ.get("GLIMPSE_EDITOR_BIN", "build/editor")).resolve(strict=True)
trials = int(sys.argv[1]) if len(sys.argv) > 1 else 5
assert trials > 0
sample = Path.home() / "été.txt"
original = "\n".join(f"{i:05d} · Déjà l’été à Zürich — aperçu de texte UTF-8."
                     for i in range(1, 10001)).encode()
assert len(original) < 1024**2 and len(original.splitlines()) == 10000
env = dict(os.environ, LD_PRELOAD=str(Path.home() / "observe.so"), G_DEBUG="fatal-criticals")
keys = Keyboard(Gio.bus_get_sync(Gio.BusType.SESSION))


def ctrl(key):
    for held in (True, False):
        keys.send("NotifyKeyboardKeysym", GLib.Variant("(ub)", (0xffe3, held)))
        if held:
            keys.press(key)


def duration(app, event, start):
    deadline = time.monotonic() + 10
    while select.select([app.stderr], [], [], max(0, deadline - time.monotonic()))[0]:
        line = app.stderr.readline().decode()
        if not line:
            raise RuntimeError((event, app.wait(timeout=1)))
        line = line.strip()
        if not line: continue
        if line.startswith("paint "):
            _, label, stamp = line.split()
            assert label == event, line
            elapsed = (int(stamp) - start) / 1000
            assert elapsed >= 0
            return elapsed
        print(line, file=sys.stderr)
    raise TimeoutError(event)


def once():
    sample.write_bytes(original)
    start = GLib.get_monotonic_time()
    with subprocess.Popen([binary, "--", sample], env=env, stderr=subprocess.PIPE, bufsize=0) as app:
        try:
            opening = duration(app, "first", start)
            time.sleep(2.5)
            keys.focus()
            keys.press(0xffe1)
            time.sleep(.15)
            ctrl(0xff50)  # Establish a visible cursor at the start before Ctrl+End.
            duration(app, "home", start)
            times = [opening]
            for event, send, key in [("end", ctrl, 0xff57), ("typed", keys.press, ord("x")),
                                     ("saved", ctrl, ord("s"))]:
                time.sleep(.15)
                start = GLib.get_monotonic_time()
                send(key)
                times.append(duration(app, event, start))
            assert sample.read_bytes() == original + b"x"
            ctrl(ord("w"))
            assert app.wait(timeout=5) == 0
            return times
        finally:
            if app.poll() is None:
                app.kill()


try:
    print(binary, "UTF-8 LF 10000 lines", len(original), "bytes", "trials", trials, flush=True)
    print("ms: launch→paint  Ctrl+End→visible  x→modified  Ctrl+S→clean", flush=True)
    print("warmup", once(), flush=True)
    runs = []
    for i in range(trials):
        runs.append(once())
        print(i + 1, runs[-1], flush=True)
    for name, aggregate in [("median", statistics.median), ("max", max)]:
        print(name, *(round(aggregate(column), 2) for column in zip(*runs)), flush=True)
finally:
    keys.send("Stop")
