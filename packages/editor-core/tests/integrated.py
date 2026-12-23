"""Keyboard roundtrip through the actual preview window in private Mutter."""
from pathlib import Path
import subprocess
import sys
import time
from gi.repository import Gio, GLib
from keyboard import Keyboard

keys = Keyboard(Gio.bus_get_sync(Gio.BusType.SESSION))
sample = Path.home() / "été.blood"
original = b"\xef\xbb\xbf" + "pub fn café() {}\r\n".encode()
sample.write_bytes(original)
sample.chmod(0o640)
other = Path.home() / "voisin.txt"
other.write_text("Voisin")
log = Path.home() / "glimpse.log"


def ctrl(key):
    for pressed in (True, False):
        keys.send("NotifyKeyboardKeysym", GLib.Variant("(ub)", (0xffe3, pressed)))
        if pressed:
            keys.press(ord(key) if isinstance(key, str) else key)
    time.sleep(.15)


def session(reopen):
    with log.open("w") as stream, subprocess.Popen(
        [sys.argv[1], "--", sample, other], stderr=stream
    ) as app:
        try:
            for _ in range(250):
                if " text " in log.read_text():
                    break
                if app.poll() is not None:
                    raise RuntimeError(log.read_text())
                time.sleep(.05)
            else:
                raise TimeoutError(log.read_text())
            time.sleep(.75)
            keys.focus()
            keys.press(0xffe1)
            time.sleep(.2)
            ctrl("e")
            ctrl(0xff57)  # End
            if reopen:
                keys.press(ord("y"))
                ctrl("w")
                time.sleep(.5)
                keys.press(0xff1b)  # Cancel close
                time.sleep(.25)
                assert app.poll() is None
                ctrl("z")
            else:
                keys.press(ord("a"))
                ctrl("z")
                keys.press(ord(" "))
                keys.press(0xff51)  # Left stays inside the document
                keys.press(ord("x"))
                assert sample.read_bytes() == original
                ctrl("s")
            ctrl("e")
            keys.press(0xff53)  # Right returns to folder navigation
            time.sleep(.5)
            assert "frame 2 text" in log.read_text()
            keys.press(ord(" "))
            assert app.wait(timeout=5) == 0
            assert "CRITICAL" not in log.read_text()
        finally:
            if app.poll() is None:
                app.kill()
            print(log.read_text())
    assert sample.read_bytes() == original + b"x ", sample.read_bytes()
    assert sample.stat().st_mode & 0o777 == 0o640
    assert other.read_text() == "Voisin"


try:
    session(False)
    session(True)
    print("Glimpse edit, undo, save, reopen, cancel close, preview navigation OK")
finally:
    keys.send("Stop")
