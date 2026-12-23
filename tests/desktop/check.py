"""Exercise the actual executable on a private compositor and bus."""
import os
import select
import statistics
import subprocess
import sys
import tempfile
import time
from pathlib import Path
from keyboard import Keyboard
from gi.repository import Gio, GLib

assert os.environ["WAYLAND_DISPLAY"].startswith("glimpse-test-")
binary = Path(os.environ.get("GLIMPSE_BIN", "build/glimpse")).resolve()
service = "org.gnome.NautilusPreviewer"
bus = Gio.bus_get_sync(Gio.BusType.SESSION)
path = "/org/gnome/NautilusPreviewer"


def call(method, params=None):
    bus.call_sync(service, path, service+"2", method, params, None,
                  Gio.DBusCallFlags.NO_AUTO_START, 3000, None)


def frame(app, expected, generation=1):
    while select.select([app.stderr], [], [], 10)[0]:
        line = app.stderr.readline().decode().strip()
        if not line:
            raise RuntimeError(f"Exited before frame: {app.poll()}")
        if line.startswith("frame "):
            _, number, page, stamp = line.split()
            if int(number) < generation:
                continue
            assert (int(number), page) == (generation, expected), line
            return int(stamp)
        print(line, file=sys.stderr)
        assert "CRITICAL" not in line
    raise TimeoutError(expected)


def launch(file, page):
    before = time.monotonic_ns() // 1000
    with subprocess.Popen([binary, "--", file], stderr=subprocess.PIPE, bufsize=0) as app:
        try:
            return (frame(app, page) - before) / 1000
        finally:
            app.terminate()


def stress(files):
    with subprocess.Popen([binary, "--nautilus"], stderr=subprocess.PIPE, bufsize=0) as app:
        try:
            for n in range(500):
                if bus.call_sync("org.freedesktop.DBus", "/org/freedesktop/DBus",
                                 "org.freedesktop.DBus", "NameHasOwner",
                                 GLib.Variant("(s)", (service,)), None, 0, 1000, None).unpack()[0]:
                    break
                time.sleep(.01)
            else:
                raise TimeoutError(service)
            for i in range(100):
                f = files[i % len(files)]
                call("ShowFile", GLib.Variant("(ssbs)", (f.as_uri(), "", False, "")))
            frame(app, "text", 100)
            if "--bench" in sys.argv:
                durations = {"text": [], "image": []}
                for i in range(60):
                    kind = "image" if i % 2 else "text"
                    before = time.monotonic_ns() // 1000
                    call("ShowFile", GLib.Variant("(ssbs)", (files[i % 2].as_uri(), "", False, "")))
                    durations[kind].append((frame(app, kind, i + 101) - before) / 1000)
                for kind, samples in durations.items():
                    print(kind, "same process 30, median ms", statistics.median(samples),
                          "p95", sorted(samples)[28], flush=True)
            call("Close")
            count = 160 if "--bench" in sys.argv else 100
            samples = {"text": [], "image": []}
            for i in range(60 if "--bench" in sys.argv else 2):
                time.sleep(.05)
                visible = bus.call_sync(service, path, "org.freedesktop.DBus.Properties",
                    "Get", GLib.Variant("(ss)", (service + "2", "Visible")),
                    None, Gio.DBusCallFlags.NO_AUTO_START, 1000, None).unpack()[0]
                assert not visible
                kind = "image" if i % 2 else "text"
                before = time.monotonic_ns() // 1000
                call("ShowFile", GLib.Variant("(ssbs)", (files[i % 2].as_uri(), "", True, "")))
                samples[kind].append((frame(app, kind, i + count + 1) - before) / 1000)
                call("Close")
            if "--bench" in sys.argv:
                for kind, values in samples.items():
                    print(kind, "reopen 30, median ms", statistics.median(values),
                          "p95", sorted(values)[28], flush=True)
            time.sleep(.5)
            print([line for line in Path(f"/proc/{app.pid}/status").read_text().splitlines()
                   if line.startswith(("VmRSS:", "RssAnon:"))], flush=True)
            assert app.wait(timeout=34) == 0
            print("100 ShowFile, last frame text, Close OK", flush=True)
        finally:
            if app.poll() is None:
                app.kill()


with tempfile.TemporaryDirectory() as d:
    root = Path(d)
    text = root / "café été.txt"
    text.write_text("Glimpse · été\n" * 100)
    jpg = root / "démo.jpg"
    png = root / "no-extension"
    broken = root / "broken.jpg"
    broken.write_bytes(b"\xff\xd8\xff\x00")
    subprocess.run(["magick", "-size", "1280x720", "gradient:#302244-#bc99ee", jpg], check=True)
    subprocess.run(["magick", jpg, "PNG:"+str(png)], check=True)
    for f, page in [(jpg, "image"), (text, "text")]:
        first = launch(f, page)
        print(f.name, f.stat().st_size, "bytes, first ms", first, flush=True)
        if "--bench" in sys.argv:
            samples = sorted(launch(f, page) for _ in range(30))
            print("warm 30, median ms", statistics.median(samples), "p95", samples[28], flush=True)
    for f, page in [(png, "image"), (text.as_uri(), "text"), (broken, "fallback"),
                    (root/"missing", "fallback"), ("sftp://example.invalid/a", "fallback")]:
        launch(f, page)
    large = root / "large.log"
    large.write_text("Glimpse · été\n" * 100000)
    print("large log", large.stat().st_size, "bytes, first ms", launch(large, "text"), flush=True)
    if "--standalone" not in sys.argv:
        stress([text, jpg, broken])
    keyboard = Keyboard(bus)
    with subprocess.Popen([binary, text, jpg, broken], stderr=subprocess.PIPE, bufsize=0) as app:
        try:
            frame(app, "text")
            time.sleep(.25)
            keyboard.focus()
            keyboard.press(0xffe1)  # Attach the virtual keyboard before the first shortcut.
            time.sleep(.15)
            for i, (key, page) in enumerate([(0xff53, "image"), (0xff53, "fallback"),
                                              (0xff51, "image"), (0xff51, "text")], 2):
                keyboard.press(key)
                frame(app, page, i)
                if i == 2:
                    keyboard.press(0xffc8)  # F11
                    time.sleep(.45)
                    keyboard.press(0xff1b)  # Esc leaves fullscreen, keeping the window
                    time.sleep(.3)
                    keyboard.press(0xffab)  # KP_Add
                    keyboard.press(0xffad)  # KP_Subtract
            keyboard.press(0x20)
            assert app.wait(timeout=3) == 0
            print("Keyboard navigation and Space OK")
        finally:
            if app.poll() is None:
                app.kill()
            keyboard.send("Stop")
