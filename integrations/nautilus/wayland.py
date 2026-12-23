"""Run exclusively under test-wayland, with an isolated home and Mutter."""
import time
import subprocess
from pathlib import Path
from keyboard import Keyboard
from gi.repository import Gio, GLib

bus = Gio.bus_get_sync(Gio.BusType.SESSION)
keys = Keyboard(bus)
home = Path.home()
service = "org.gnome.NautilusPreviewer"


def owned():
    return bus.call_sync("org.freedesktop.DBus", "/org/freedesktop/DBus",
                         "org.freedesktop.DBus", "NameHasOwner",
                         GLib.Variant("(s)", (service,)), None, 0, 1000, None).unpack()[0]


def hidden():
    return owned() and not bus.call_sync(service, "/org/gnome/NautilusPreviewer",
        "org.freedesktop.DBus.Properties", "Get",
        GLib.Variant("(ss)", (service + "2", "Visible")), None,
        Gio.DBusCallFlags.NO_AUTO_START, 1000, None).unpack()[0]


def wait(test):
    for _ in range(150):
        if test():
            time.sleep(.25)
            return
        time.sleep(.05)
    raise TimeoutError(test)


def frames(count):
    wait(lambda: (home/"log").read_text().count("\nframe ") >= count)


with (home/"events").open("w") as log:
    monitor = subprocess.Popen(["stdbuf", "-oL", "dbus-monitor", "--session",
                                "interface='org.gnome.NautilusPreviewer2'"], stdout=log)
    app = subprocess.Popen(["nautilus", "--select", home/"files/a.txt"])
    try:
        wait(owned)
        time.sleep(1.7)
        keys.press(0xffe1)
        time.sleep(.2)
        keys.press(0x20)
        frames(1)
        keys.press(0xff53)
        frames(2)
        keys.press(0xff53)
        frames(3)
        wait(lambda: "mpv: frame" in (home/"log").read_text())
        keys.press(0xff53)
        frames(4)
        wait(lambda: "viewer rendered" in (home/"log").read_text())
        for n in range(5, 8):
            keys.press(0xff51)
            frames(n)
        keys.press(0x20)
        wait(hidden)
        keys.press(0x20)
        frames(8)
        if Gio.AppInfo.get_default_for_type("text/plain", False).get_id() != "record.desktop":
            raise RuntimeError("The temporary text handler is required")
        keys.press(0xff0d)
        wait((home/"received").exists)
        assert (home/"received").read_text().strip() == str(home/"files/a.txt")
        assert owned()
        keys.press(0xff1b)
        wait(hidden)
    finally:
        keys.send("Stop")
        monitor.terminate()
        app.terminate()
