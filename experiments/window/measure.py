#!/usr/bin/env python3
"""Measure the first nonempty Wayland commit for the application's own toplevel."""
import csv
import math
import os
from pathlib import Path
import re
import selectors
import statistics
import subprocess
import sys
import time

# Only accept the surface explicitly passed to xdg_wm_base.get_xdg_surface.
# This excludes cursor buffers, subsurfaces and GTK's initial empty commit.
ROLE = re.compile(rb"\.get_xdg_surface\(.*?, (wl_surface[#@][0-9]+)\)")
ATTACH = re.compile(rb"(wl_surface[#@][0-9]+)\.attach\(wl_buffer[#@]")
COMMIT = re.compile(rb"(wl_surface[#@][0-9]+)\.commit\(")
RSS = re.compile(rb"^VmRSS:\s+(\d+) kB", re.MULTILINE)


def sample(executable, renderer):
    env = dict(os.environ, WAYLAND_DEBUG="client", GDK_BACKEND="wayland")
    env.pop("GSK_RENDERER", None)
    if renderer:
        env["GSK_RENDERER"] = renderer
    start = time.monotonic_ns()
    proc = subprocess.Popen([executable], stderr=subprocess.PIPE, stdout=subprocess.DEVNULL, env=env)
    trace = bytearray()
    try:
        role = attached = None
        offset = 0
        with selectors.DefaultSelector() as sel:
            sel.register(proc.stderr, selectors.EVENT_READ)
            while time.monotonic_ns() - start < 15_000_000_000:
                if not sel.select(1):
                    continue
                chunk = os.read(proc.stderr.fileno(), 65536)
                received = time.monotonic_ns()
                if not chunk:
                    break
                trace.extend(chunk)
                while (end := trace.find(b"\n", offset)) >= 0:
                    line = trace[offset:end]
                    offset = end + 1
                    if b"-> " not in line:
                        continue
                    if role is None and (match := ROLE.search(line)):
                        role = match[1]
                    elif (match := ATTACH.search(line)) and match[1] == role:
                        attached = received
                    elif attached and (match := COMMIT.search(line)) and match[1] == role:
                        status = Path(f"/proc/{proc.pid}/status").read_bytes()
                        rss = int(RSS.search(status)[1])
                        if "WINDOW_TRACE" in os.environ:
                            Path(os.environ["WINDOW_TRACE"], executable.name + (renderer or "") + ".log").write_bytes(trace)
                        return (attached - start) / 1e6, (received - start) / 1e6, rss
        raise RuntimeError(f"No buffer commit from {executable}: {trace[-2500:]!r}")
    finally:
        proc.terminate()
        try:
            proc.wait(timeout=2)
        except subprocess.TimeoutExpired:
            proc.kill()
            proc.wait()
        proc.stderr.close()


def main():
    if not re.fullmatch(r"glimpse-test-\d+", os.environ.get("WAYLAND_DISPLAY", "")) or "DISPLAY" in os.environ:
        sys.exit("Run through experiments/headless on a private display.")
    folder = Path(os.environ.get("WINDOW_BUILD", Path(__file__).resolve().parents[2] / "build/window"))
    variants = [
        ("Blood", folder / "blood-window", None),
        ("GTK", folder / "gtk-window", None),
        ("GTK-Cairo", folder / "gtk-window", "cairo"),
    ]
    rows = {name: [] for name, _, _ in variants}
    writer = csv.writer(sys.stdout, lineterminator="\n")
    writer.writerow(["index", "variant", "attach_ms", "commit_ms", "rss_KiB"])
    for index in range(31):
        # Each variant takes each position ten times among the 30 warm starts.
        shift = index % len(variants)
        for name, binary, renderer in variants[shift:] + variants[:shift]:
            attach, commit, rss = sample(binary, renderer)
            rows[name].append((attach, commit, rss / 1024))
            writer.writerow([index, name, f"{attach:.3f}", f"{commit:.3f}", rss])
            sys.stdout.flush()
            time.sleep(.1)
    for name, data in rows.items():
        print(name, "first / warm median / warm p95", file=sys.stderr)
        for field, column in zip(("attach ms", "commit ms", "RSS MiB"), zip(*data)):
            warm = sorted(column[1:])
            p95 = warm[math.ceil(.95 * len(warm)) - 1]
            print(f"{field}: {column[0]:.2f} / {statistics.median(warm):.2f} / {p95:.2f}", file=sys.stderr)


if __name__ == "__main__":
    main()
