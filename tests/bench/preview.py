"""Time ShowFile to GTK after-paint. Optionally compare another build."""
from pathlib import Path
import os
import runpy
import select
import statistics
import subprocess
import sys
import time

from gi.repository import Gio, GLib
from keyboard import Keyboard

assert os.environ["WAYLAND_DISPLAY"].startswith("glimpse-test-")
bus = Gio.bus_get_sync(Gio.BusType.SESSION)
service = "org.gnome.NautilusPreviewer"
dbus = "org.freedesktop.DBus"
pdf = Path.home() / "stations.pdf"
text = Path.home() / "notes.txt"
runpy.run_path("tests/bench/pdf")["report"](pdf)
text.write_text("\n".join(f"{i:05d} · Déjà l’été à Zürich — aperçu de texte UTF-8."
                           for i in range(1, 10001)), encoding="utf-8")
files = [(pdf, "image"), (text, "text")]


def call(method, args=None):
    bus.call_sync(service, "/org/gnome/NautilusPreviewer", service+"2", method, args,
                  None, Gio.DBusCallFlags.NO_AUTO_START, 3000, None)


def show(app, file, page, index):
    start = GLib.get_monotonic_time()
    call("ShowFile", GLib.Variant("(ssbs)", (file.as_uri(), "", False, "")))
    while select.select([app.stderr], [], [], 10)[0]:
        line = app.stderr.readline().decode().strip()
        if app.poll() is not None or "CRITICAL" in line:
            raise RuntimeError(line)
        if line.startswith("frame "):
            _, generation, kind, stamp = line.split()
            assert (int(generation), kind) == (index, page), line
            return (int(stamp) - start) / 1000
    raise TimeoutError(page)


def navigate(app):
    keyboard = Keyboard(bus)
    try:
        time.sleep(.5)
        keyboard.focus()
        keyboard.press(0xffe1)
        time.sleep(.6)
        for label, sequence in (("PageDown", range(2, 12)), ("PageUp", range(10, 0, -1))):
            values = []
            for target in sequence:
                time.sleep(.15)
                start = GLib.get_monotonic_time()
                keyboard.press(0xff56 if label == "PageDown" else 0xff55)
                while select.select([app.stderr], [], [], 4)[0]:
                    line = app.stderr.readline().decode().strip()
                    if app.poll() is not None or "CRITICAL" in line:
                        raise RuntimeError(line)
                    if line.startswith(f"painted-page {target} "):
                        elapsed = (int(line.split()[-1]) - start) / 1000
                        if elapsed >= 0:
                            values.append(elapsed)
                            break
                else:
                    raise TimeoutError((label, target))
            print(label, "key to after-paint (ms)", "median", round(statistics.median(values), 2),
                  "max", round(max(values), 2), "samples", values, flush=True)
    finally:
        keyboard.send("Stop")


def measure(binary, first=None):
    rows = {pdf: [], text: []}
    env = dict(os.environ, LD_PRELOAD=str(Path.home() / "preview.so"))
    started = GLib.get_monotonic_time()
    with subprocess.Popen([binary, "--nautilus"], env=env, stderr=subprocess.PIPE, bufsize=0) as app:
        try:
            for _ in range(500):
                if bus.call_sync(dbus, "/org/freedesktop/DBus", dbus, "NameHasOwner",
                                 GLib.Variant("(s)", (service,)), None, 0, 1000, None).unpack()[0]:
                    break
                time.sleep(.01)
            else:
                raise TimeoutError(service)
            if first:
                ready = GLib.get_monotonic_time()
                paint = show(app, *first, 1)
                return (ready - started) / 1000 + paint
            for i in range(22):
                file, page = files[i % 2]
                ms = show(app, file, page, i+1)
                if i >= 2:
                    rows[file].append(ms)
                time.sleep(.12)
                call("Close")
                time.sleep(.12)
            show(app, pdf, "image", 23)
            navigate(app)
        finally:
            app.terminate()
    for file, values in rows.items():
        print(binary, file.name, file.stat().st_size, "bytes", len(values), "reopens (ms)",
              "median", round(statistics.median(values), 2), "max", round(max(values), 2),
              "samples", values, flush=True)


builds = [Path(p).resolve(strict=True) for p in (sys.argv[1:] or ["build/glimpse"])]
if os.environ.get("GLIMPSE_BENCH_FRESH"):
    for pair in files:
        rows = {b: [] for b in builds}
        for i in range(6):
            for b in (builds if i % 2 == 0 else reversed(builds)):
                elapsed = measure(b, pair)
                if i:
                    rows[b].append(elapsed)
        for b, times in rows.items():
            print(b, pair[0].name, "launch to paint median", statistics.median(times),
                  "max", max(times), "samples", times, flush=True)
else:
    for b in builds:
        measure(b)
