"""Exercise the standalone Blood application on experiments/headless."""
import subprocess
import time
from pathlib import Path
from gi.repository import Gio
from keyboard import Keyboard

root = Path.home() / "models"
files = [root / name for name in ("triangle.glb", "broken.glb", "triangle.obj", "triangle.stl")]
keys = Keyboard(Gio.bus_get_sync(Gio.BusType.SESSION))
log = root / "viewer.log"


def wait_for(page):
    for _ in range(160):
        trace = log.read_text()
        if app.poll() is not None or "CRITICAL" in trace:
            raise RuntimeError(trace)
        if trace.count("viewer rendered") + trace.count("viewer error") >= page:
            time.sleep(.25)
            return
        time.sleep(.05)
    raise RuntimeError(log.read_text())


with log.open("w") as stream, subprocess.Popen(
    ["build/viewer3d", "--", *files], stderr=stream
) as app:
    try:
        wait_for(1)
        keys.focus()
        keys.press(0xffe1)
        time.sleep(.2)
        for key in [ord("f"), ord("0"), 0xffc8, 0xff1b]:
            keys.press(key)
            time.sleep(.2)
        for page, key in enumerate([0xff53, 0xff53, 0xff53, 0xff53, 0xff51], 2):
            keys.press(key)
            wait_for(page)
        keys.press(0xff1b)
        assert app.wait(timeout=4) == 0
        trace = log.read_text()
        print(trace)
        assert trace.count("viewer rendered") == 5
        assert trace.count("viewer error") == 1
        assert "CRITICAL" not in trace
    finally:
        if app.poll() is None:
            app.kill()
        keys.send("Stop")
