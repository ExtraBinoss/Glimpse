"""One real NautilusPreviewer service, one window, no audible output."""
from pathlib import Path
import os, select, subprocess, tempfile, time
from gi.repository import Gio, GLib
from keyboard import Keyboard

assert os.environ["WAYLAND_DISPLAY"].startswith("glimpse-test-")
bus = Gio.bus_get_sync(Gio.BusType.SESSION)
keys = Keyboard(bus)
service = "org.gnome.NautilusPreviewer"
binary = Path(os.environ.get("GLIMPSE_BIN", "build/glimpse")).resolve()
os.environ.update(GLIMPSE_MPV_SILENT="1", GLIMPSE_MPV_TRACE="1", GLIMPSE_TRACE="1")

def wait_for(*markers):
    markers = set(markers)
    deadline = time.monotonic() + 10
    while markers and select.select([app.stderr], [], [], max(0, deadline-time.monotonic()))[0]:
        line = app.stderr.readline().decode().strip()
        print(line, flush=True)
        assert line and "CRITICAL" not in line and "viewer error" not in line, line
        markers = {m for m in markers if m not in line}
    assert not markers, markers

with tempfile.TemporaryDirectory() as d:
    root = Path(d)
    subprocess.run(["python3", "bindings/models/import/tests/fixtures.py", d], check=True)
    for name, source, codec in [("clip.mp4", "testsrc2=size=480x270:rate=15", "libx264"),
                                ("sample.wav", "sine=frequency=300", "pcm_s16le")]:
        subprocess.run(["ffmpeg","-v","error","-f","lavfi","-i",source,"-t","2","-threads","2","-c",codec,root/name],check=True)
    subprocess.run(["magick","-size","400x300","gradient:red-blue",root/"pic.png"],check=True)
    (root/"sample.json").write_text('{"name":"Glimpse"}')
    with subprocess.Popen([binary,"--nautilus"],stderr=subprocess.PIPE,bufsize=0) as app:
        try:
            for n in range(500):
                if bus.call_sync("org.freedesktop.DBus", "/org/freedesktop/DBus","org.freedesktop.DBus",
                    "NameHasOwner",GLib.Variant("(s)",(service,)),None,0,1000,None).unpack()[0]:
                    break
                time.sleep(.01)
            for i,(name,page,markers) in enumerate([
                    ("pic.png","image",[]), ("clip.mp4","player",["mpv: frame","mpv: loaded"]),
                    ("triangle.glb","model3d",["mpv: stopped","viewer rendered"]),
                    ("pic.png","image",[]), ("sample.wav","player",["mpv: loaded"]),
                    ("sample.json","text",["mpv: stopped"])],1):
                start=time.monotonic()
                bus.call_sync(service,"/org/gnome/NautilusPreviewer",service+"2","ShowFile",
                    GLib.Variant("(ssbs)",((root/name).as_uri(),"",False,"")),None,
                    Gio.DBusCallFlags.NO_AUTO_START,3000,None)
                wait_for(f"frame {i} {page}",*markers)
                print(name,round((time.monotonic()-start)*1000,1),"ms",flush=True)
                if i == 1:
                    assert "libmpv" not in Path(f"/proc/{app.pid}/maps").read_text()
                    time.sleep(.25)
                    keys.focus()
                    keys.press(0xffe1)
                    time.sleep(.15)
                    for _ in range(2):
                        keys.press(ord("h"))
                        time.sleep(.3)
                elif i == 2:
                    keys.press(ord("k"))
                    wait_for("mpv: pause=1")
                elif i == 3:
                    keys.press(0xffc8)
                    time.sleep(.4)
                    keys.press(0xff1b)
                    time.sleep(.4)
            keys.press(0x20)
            time.sleep(.2)
            assert app.poll() is None
        finally:
            if app.poll() is None: app.terminate()
