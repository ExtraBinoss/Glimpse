"""Install or erase the test packages in an empty root under unshare -Ur."""
import os
from pathlib import Path
import sys
import rpm

root = Path(sys.argv[1]).resolve()
if (os.getuid() != 0 or root != Path.home().resolve() / "root"
        or not root.is_dir() or root.owner() != "root"):
    raise RuntimeError("Run via packaging/fedora/test only")

ts = rpm.TransactionSet(str(root))
ts.setFlags(rpm.RPMTRANS_FLAG_NOSCRIPTS | rpm.RPMTRANS_FLAG_NOTRIGGERS |
            rpm.RPMTRANS_FLAG_NOPLUGINS)
opened = {}


def callback(event, amount, total, key, data):
    if event == rpm.RPMCALLBACK_INST_OPEN_FILE:
        opened[key] = os.open(key, os.O_RDONLY)
        return opened[key]
    if event == rpm.RPMCALLBACK_INST_CLOSE_FILE:
        os.close(opened.pop(key))


packages = {"glimpse-preview", "glimpse-player", "glimpse-editor", "glimpse-viewer3d"}
if sys.argv[2] == "install":
    for filename in sys.argv[3:]:
        with open(filename, "rb") as stream:
            header = ts.hdrFromFdno(stream)
        packages.remove(header["name"])
        ts.addInstall(header, filename, "i")
elif sys.argv[2] == "erase":
    for header in ts.dbMatch():
        packages.remove(header["name"])
        ts.addErase(header)
if packages:
    raise RuntimeError(f"Missing RPMs {packages}")
ts.order()
# This disposable RPM database contains no system packages. Check dynamic
# dependencies against the host libraries separately in the test script.
result = ts.run(callback, None)
if result is not None:
    raise RuntimeError(result)
