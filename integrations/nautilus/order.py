"""One private compositor per stage, sharing only the temporary profile."""
from pathlib import Path
import os
import re
import subprocess
import sys
import time
from gi.repository import Gio, GLib
from keyboard import Keyboard

stage = sys.argv[1]
home = Path.home()
bus = Gio.bus_get_sync(Gio.BusType.SESSION)
keys = Keyboard(bus)
service = "org.gnome.NautilusPreviewer"
path = "/org/gnome/NautilusPreviewer"
events = home/"events"
folder = home/"files"


def wait(test):
    for _ in range(160):
        if test():
            time.sleep(.25)
            return
        time.sleep(.05)
    raise RuntimeError((home/"log").read_text()[-500:])


def owner():
    return bus.call_sync("org.freedesktop.DBus", "/org/freedesktop/DBus",
                         "org.freedesktop.DBus", "NameHasOwner",
                         GLib.Variant("(s)", (service,)), None, 0, 1000, None).unpack()[0]


def frame(n):
    wait(lambda: (home/"log").read_text().count("\nframe ") >= n)


def selected():
    return re.findall(r'member=ShowFile\n\s*string "file://[^"]*/([^/"]+)"', events.read_text())


print("stage", stage, flush=True)
if stage == "sorted":
    prefs = Gio.Settings.new("org.gnome.nautilus.preferences")
    prefs.set_boolean("default-sort-in-reverse-order", True)
    Gio.Settings.sync()
with events.open("w") as stream:
    monitor = subprocess.Popen(["stdbuf", "-oL", "dbus-monitor", "--session",
                                "interface='org.gnome.NautilusPreviewer2'"], stdout=stream)
    app = subprocess.Popen(["nautilus", "--select", folder/"z-orbit.txt"])
    try:
        wait(owner)
        time.sleep(1.7)
        keys.press(0xffe1)
        time.sleep(.2)
        if stage == "search":
            for pressed in (True, False):
                keys.send("NotifyKeyboardKeysym", GLib.Variant("(ub)", (0xffe3, pressed)))
                if pressed:
                    keys.press(ord("f"))
            time.sleep(.25)
            for letter in "orbit":
                keys.press(ord(letter))
            time.sleep(1.7)
            keys.press(0xff54)
            time.sleep(.25)
            keys.press(0xff50)
            time.sleep(.25)
        if stage != "restored":
            keys.press(0x20)
            frame(1)
            keys.press(0xff53)
            frame(2)
            result = selected()
            if stage == "sorted":
                assert result == ["z-orbit.txt", "m-other.txt"], result
            else:
                assert sorted(result) == ["a-orbit.txt", "z-orbit.txt"], result
            keys.press(0xff1b)
            time.sleep(.25)
            bus.call_sync(service, path, service+"2", "ShowFile",
                          GLib.Variant("(ssbs)", ("sftp://example.invalid/a", "", False, "")),
                          None, Gio.DBusCallFlags.NO_AUTO_START, 2000, None)
            frame(3)
            assert "frame 3 fallback" in (home/"log").read_text()
        else:
            xml = bus.call_sync(service, path, "org.freedesktop.DBus.Introspectable", "Introspect",
                                None, None, 0, 2000, None).unpack()[0]
            assert 'type="q"' in xml
            with subprocess.Popen([os.environ["GLIMPSE_BIN"], folder/"a-orbit.txt"]) as viewer:
                try:
                    frame(1)
                    assert "frame 1 text" in (home/"log").read_text()
                finally:
                    viewer.terminate()
    finally:
        print("selected", selected(), flush=True)
        keys.send("Stop")
        monitor.terminate()
        app.terminate()
