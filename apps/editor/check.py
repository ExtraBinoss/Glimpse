"""Keyboard roundtrip with an isolated home, D-Bus and Wayland compositor."""
from pathlib import Path
import os
import subprocess
import time
from gi.repository import Gio, GLib
from keyboard import Keyboard

keys = Keyboard(Gio.bus_get_sync(Gio.BusType.SESSION))
sample = Path.home() / "été.blood"
original = b"\xef\xbb\xbf" + "pub fn café() {}\r\n".encode()
sample.write_bytes(original)
sample.chmod(0o640)
log = Path.home() / "editor.log"


def ctrl(key):
    for pressed in (True, False):
        keys.send("NotifyKeyboardKeysym", GLib.Variant("(ub)", (0xffe3, pressed)))
        if pressed:
            keys.press(ord(key) if isinstance(key, str) else key)
    time.sleep(.15)


def session(reopen):
    with log.open("w") as stream, subprocess.Popen(
        [os.environ.get("GLIMPSE_EDITOR_BIN", "build/editor"), "--", sample], stderr=stream
    ) as app:
        try:
            for _ in range(250):
                if "editor ready" in log.read_text():
                    break
                if app.poll() is not None:
                    raise RuntimeError(log.read_text())
                time.sleep(.05)
            else:
                raise TimeoutError(log.read_text())
            time.sleep(1.25)
            keys.focus()
            keys.press(0xffe1)
            time.sleep(.2)
            ctrl(0xff57)  # End
            if reopen:
                keys.press(ord("y"))
                ctrl("w")
                time.sleep(.35)
                keys.press(0xff1b)  # Cancel close
                time.sleep(.25)
                assert app.poll() is None
                ctrl("z")
            else:
                keys.press(ord("a"))
                ctrl("z")
                keys.press(ord("x"))
                keys.press(32)
                keys.press(ord("y"))
                assert sample.read_bytes() == original
                ctrl("s")
                for _ in range(60):
                    if sample.read_bytes() == original + b"x y":
                        break
                    time.sleep(.05)
                assert sample.read_bytes() == original + b"x y", sample.read_bytes()
            ctrl("w")
            assert app.wait(timeout=5) == 0
            assert "CRITICAL" not in log.read_text()
        finally:
            if app.poll() is None:
                app.kill()
            print(log.read_text())
    assert sample.read_bytes() == original + b"x y", sample.read_bytes()
    assert sample.stat().st_mode & 0o777 == 0o640


try:
    session(False)
    session(True)
    print("Editor undo, save, reopen, cancel close, BOM, CRLF and mode OK")
finally:
    keys.send("Stop")
