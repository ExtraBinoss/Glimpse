"""Exercise the installed preview, MIME registry and per-user opt-in."""
from pathlib import Path
import os
import subprocess
import time
from gi.repository import Gio, GLib
from keyboard import Keyboard

keys = Keyboard(Gio.bus_get_sync(Gio.BusType.SESSION))
home = Path.home()
apps = home / "root/usr/share/applications"
for mime, name in (("text/plain", "Editor"), ("image/png", "Preview"),
                   ("model/obj", "Viewer3D"), ("video/mp4", "Player")):
    handlers = [app.get_id() for app in Gio.AppInfo.get_all_for_type(mime)]
    assert f"io.github.glimpse.{name}.desktop" in handlers, (mime, handlers)

service = home / "data/dbus-1/services/org.gnome.NautilusPreviewer.service"
assert not service.exists()
subprocess.run(["glimpse-nautilus", "enable", "--replace-sushi"], check=True)
assert str((home / "root/usr/bin/glimpse").resolve()) in service.read_text()
subprocess.run(["glimpse-nautilus", "disable"], check=True)
assert not service.exists()

# Limit candidate applications to the four packages under test.
resources = home / "resources"
resources.mkdir()
for name in ("icons", "mime", "glib-2.0"):
    (resources / name).symlink_to(Path("/usr/share") / name)
env = dict(os.environ, XDG_DATA_DIRS=f"{apps.parent}:{resources}")


def ctrl(letter):
    for pressed in (True, False):
        keys.send("NotifyKeyboardKeysym", GLib.Variant("(ub)", (0xffe3, pressed)))
        if pressed:
            keys.press(ord(letter))


log = home / "trace"
with log.open("w") as stream:
    subprocess.run(["gio", "launch", apps / "io.github.glimpse.Preview.desktop",
                    home / "Mon été.txt"], stderr=stream, check=True, env=env)
    for _ in range(200):
        if "frame 1 text " in log.read_text():
            break
        time.sleep(.05)
    else:
        raise TimeoutError(log.read_text())
    time.sleep(.3)
    keys.focus()
    keys.press(0xffe1)
    time.sleep(.25)
    ctrl("o")
    time.sleep(.6)
    assert "editor ready" not in log.read_text()
    keys.press(0xff0d)
    for _ in range(120):
        if "editor ready" in log.read_text():
            break
        time.sleep(.05)
    else:
        raise TimeoutError(log.read_text())
    time.sleep(.5)
    ctrl("w")
    time.sleep(.4)
    keys.press(0x20)
    time.sleep(.3)
    keys.send("Stop")
assert "CRITICAL" not in log.read_text()

if Path("/usr/libexec/org.gnome.NautilusPreviewer").is_file():
    subprocess.run(["gdbus", "call", "--session", "--dest", "org.freedesktop.DBus",
                    "--object-path", "/org/freedesktop/DBus", "--method",
                    "org.freedesktop.DBus.ReloadConfig"], check=True)
    subprocess.run(["gdbus", "call", "--session", "--dest", "org.gnome.NautilusPreviewer",
                    "--object-path", "/org/gnome/NautilusPreviewer", "--method",
                    "org.freedesktop.DBus.Peer.Ping"], check=True)
    sushi = subprocess.check_output(
        ["gdbus", "introspect", "--session", "--dest", "org.gnome.NautilusPreviewer",
         "--object-path", "/org/gnome/NautilusPreviewer"], text=True)
    assert "SelectionEvent(q" in sushi, sushi
    print("Sushi · activation vérifiée sur le bus privé")
