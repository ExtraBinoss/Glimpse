"""Input on the private Mutter instance created by experiments/headless."""
from pathlib import Path
import os
from gi.repository import GLib, Gio


class Keyboard:
    name = "org.gnome.Mutter.RemoteDesktop"

    def __init__(self, bus):
        self.bus = bus
        pid = bus.call_sync("org.freedesktop.DBus", "/org/freedesktop/DBus",
                            "org.freedesktop.DBus", "GetConnectionUnixProcessID",
                            GLib.Variant("(s)", (self.name,)), None, 0, 1000, None).unpack()[0]
        cmd = Path(f"/proc/{pid}/cmdline").read_bytes().split(b"\0")
        if b"--headless" not in cmd or os.environ["WAYLAND_DISPLAY"].encode() not in cmd:
            raise RuntimeError("The virtual compositor is required")
        self.path = bus.call_sync(self.name, "/org/gnome/Mutter/RemoteDesktop", self.name,
                                  "CreateSession", None, None, 0, 2000, None).unpack()[0]
        self.send("Start")

    def send(self, command, args=None):
        self.bus.call_sync(self.name, self.path, self.name+".Session",
                           command, args, None, Gio.DBusCallFlags.NO_AUTO_START, 2000, None)

    def focus(self):
        for state in (True, False):
            self.send("NotifyPointerButton", GLib.Variant("(ib)", (272, state)))

    def press(self, keysym):
        for state in (True, False):
            self.send("NotifyKeyboardKeysym", GLib.Variant("(ub)", (keysym, state)))
