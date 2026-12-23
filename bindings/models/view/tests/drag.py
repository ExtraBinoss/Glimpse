"""Inject a quick flick then a deliberate pause in the private Mutter session."""
import time
from gi.repository import Gio, GLib
from keyboard import Keyboard

pointer = Keyboard(Gio.bus_get_sync(Gio.BusType.SESSION))
pointer.send("NotifyPointerMotionRelative", GLib.Variant("(dd)", (-2000., -2000.)))
time.sleep(.1)
pointer.send("NotifyPointerMotionRelative", GLib.Variant("(dd)", (640., 360.)))
for button in (272, 273):
    time.sleep(.25)
    pointer.send("NotifyPointerButton", GLib.Variant("(ib)", (button, True)))
    for i in range(8):
        time.sleep(.016)
        pointer.send("NotifyPointerMotionRelative", GLib.Variant("(dd)", (7., 1.)))
    time.sleep(.012 if button == 272 else .22)
    pointer.send("NotifyPointerButton", GLib.Variant("(ib)", (button, False)))
pointer.send("Stop")
