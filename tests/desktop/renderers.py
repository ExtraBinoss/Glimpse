"""Alternate renderer order for each pair of fresh launches in one session."""
import os
import statistics
import subprocess
import tempfile
import time
from pathlib import Path
assert os.environ["WAYLAND_DISPLAY"].startswith("glimpse-test-")


def sample(file, renderer):
    env = dict(os.environ, GLIMPSE_TRACE="1")
    env.pop("GSK_RENDERER", None)
    if renderer:
        env["GSK_RENDERER"] = renderer
    start = time.monotonic_ns() // 1000
    with subprocess.Popen(["timeout", "8", "build/glimpse", file], env=env,
                          stderr=subprocess.PIPE) as app:
        try:
            for line in app.stderr:
                if line.startswith(b"frame "):
                    return (int(line.split()[-1]) - start) / 1000
            raise RuntimeError("No frame")
        finally:
            app.terminate()


with tempfile.TemporaryDirectory() as name:
    root = Path(name)
    text = root / "notes.txt"
    text.write_text("Glimpse · été\n" * 100)
    jpg = root / "photo.jpg"
    subprocess.run(["magick", "-size", "1280x720", "gradient:#302244-#bc99ee", jpg], check=True)
    for file in (text, jpg):
        values = {"vulkan": [], "cairo": []}
        for renderer in values:
            sample(file, renderer)
        for i in range(30):
            for renderer in (list(values) if i % 2 else reversed(values)):
                values[renderer].append(sample(file, renderer))
        for renderer, samples in values.items():
            print(file.name, renderer or "default", statistics.median(samples), sorted(samples)[28], flush=True)
