"""Measure a real local video with the pinned Blood sampler in private Mutter."""
import os, sys, time, subprocess, select
from pathlib import Path
from gi.repository import Gio, GLib
from keyboard import Keyboard

assert os.environ["WAYLAND_DISPLAY"].startswith("glimpse-test-")
bus = Gio.bus_get_sync(Gio.BusType.SESSION)
keys = Keyboard(bus)
binary = Path(os.environ.get("GLIMPSE_BIN","build/glimpse")).resolve()
root = Path.home()
clip = root/"clip.mp4"
name = "org.gnome.NautilusPreviewer"
obj = "/org/gnome/NautilusPreviewer"

if "--resident" in sys.argv:
    # Mimic the file manager owning its name on the isolated bus.
    assert bus.call_sync("org.freedesktop.DBus","/org/freedesktop/DBus","org.freedesktop.DBus",
        "RequestName",GLib.Variant("(su)",("org.gnome.Nautilus",4)),None,0,1000,None).unpack()[0]==1

def probe(lazy=False):
    env = os.environ.copy()
    if lazy: env["GLIMPSE_LAZY_MEDIA"]="1"
    print("variant", "lazy" if env.get("GLIMPSE_LAZY_MEDIA") else "default", flush=True)
    t0 = time.monotonic()
    with subprocess.Popen([binary,"--nautilus"],env=env,stderr=subprocess.PIPE,bufsize=0) as app:
        try:
            while not bus.call_sync("org.freedesktop.DBus","/org/freedesktop/DBus","org.freedesktop.DBus",
                    "NameHasOwner",GLib.Variant("(s)",(name,)),None,0,2000,None).unpack()[0]:
                assert app.poll() is None and time.monotonic()-t0 < 15
                time.sleep(.005)
            print("service_ms",round(1000*(time.monotonic()-t0),1),flush=True)
            if "--resident" in sys.argv:
                time.sleep(2)
                print("idle",*(x for x in Path(f"/proc/{app.pid}/status").read_text().splitlines() if x.startswith(("VmRSS:","RssAnon:"))),flush=True)
            for i in range(3):
                start = time.monotonic()
                bus.call_sync(name,obj,name+"2","ShowFile",GLib.Variant("(ssbs)",(clip.as_uri(),"",False,"")),
                              None,Gio.DBusCallFlags.NO_AUTO_START,5000,None)
                seen=set()
                while not {"page","mpv: frame","mpv: loaded"} <= seen:
                    assert select.select([app.stderr],[],[],10)[0], seen
                    line=app.stderr.readline().decode().strip()
                    assert line and "CRITICAL" not in line and "mpv: error" not in line, line
                    for marker in ["page","mpv: frame","mpv: loaded","stage "]:
                        if line.startswith(f"frame {i+1} player " if marker=="page" else marker):
                            print(i, round(1000*(time.monotonic()-start),1), line,flush=True)
                            seen.add(marker)
                time.sleep(.15)
                bus.call_sync(name,obj,name+"2","Close",None,None,0,2000,None)
                time.sleep(.15)
        finally:
            app.terminate()

def profile():
    cmd=["scripts/blood","profile","--bin",str(binary),"--sample","--runs","1","--warmup","0","--limit","14","--","--",str(clip)]
    with subprocess.Popen(cmd) as job:
        keys.press(0xffe1)
        sent={}
        while job.poll() is None:
            for proc in Path("/proc").glob("[0-9]*"):
                if time.monotonic() < sent.get(proc,0): continue
                try:
                    if (proc/"exe").readlink()!=binary or str(clip).encode() not in (proc/"cmdline").read_bytes().split(b"\0"): continue
                    if "/player.so" not in (proc/"maps").read_text(): continue
                except OSError: continue
                if proc in sent: keys.press(0xff1b)
                sent[proc] = time.monotonic()+1.1
            time.sleep(.05)
        assert job.returncode==0
try:
    for pair in range(int(sys.argv[1]) if len(sys.argv)>1 else 3):
        if "--compare" in sys.argv:
            assert "--resident" in sys.argv
            probe(pair % 2 == 0)
            probe(pair % 2 != 0)
        else: probe()
    if "--sample" in sys.argv: profile()
finally:
    keys.send("Stop")
