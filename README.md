# Glimpse

**A native file previewer for GNOME Files, written in [Blood](https://blood-lang.org/).**

Press **Space** in GNOME Files to preview a selection. Scroll through a PDF, play a video, rotate a 3D model or switch from reading a text file to editing it with **Ctrl+E**. Glimpse also runs directly from a terminal.

![Rotate a red trefoil knot in Glimpse](assets/trefoil.png)

| Edit the Blood source | Preview the generated landscape |
| --- | --- |
| [![Dusk.blood in the text editor](assets/editor.png)](assets/editor.png) | [![Sunset over five mountain ridges](assets/landscape.png)](assets/landscape.png) |

[Recreate the gallery](#recreate-the-gallery) with the included Blood examples.

[Install](#build-on-fedora) · [Connect Nautilus](#connect-nautilus) · [Controls](#controls) · [Tested formats](#tested-formats) · [Architecture](#architecture) · [Benchmarks](#benchmarks)

## Build on Fedora

Tested on **Fedora 44 x86-64, GNOME Wayland, GTK 4.22.5 and Clang 22.1.8**. The first build compiles Blood from source. Use a fresh parent directory. Budget at least 5 GiB of free space for the compiler, build caches and Glimpse. Run only the package installation with sudo.

```sh
sudo dnf install git curl jq tar gzip clang pkgconf-pkg-config gtk4-devel \
  json-glib-devel freetype-devel libseccomp-devel libepoxy-devel libglvnd-devel \
  python3 glib2 desktop-file-utils poppler-glib libarchive bubblewrap ghostscript
mkdir -p ~/src/glimpse-work
cd ~/src/glimpse-work
git clone https://github.com/ExtraBinoss/Glimpse.git
cd Glimpse
./scripts/setup
./build/glimpse README.md
```

[Setup](scripts/setup) fetches only the [pinned Blood revision](blood.rev) in `../blood`, verifies the Linux bootstrap archive against that revision’s SHA-256 manifest and builds the compiler and standard library in `../toolchain`. It then fetches the locked motion package and builds Glimpse. It leaves your system compiler and desktop settings alone. If a sibling directory belongs to a different toolchain, choose another parent folder. A clean run on the test machine took 7 min 52 s including downloads and the compiler bootstrap, with media disabled. The resulting Blood checkout and compiler used about 3.6 GiB together.

**Video and audio** require libmpv. Install `mpv-devel` if available from your configured repositories, then run `./scripts/build`. Alternatively, on Fedora with RPM Fusion Free enabled, use the local extraction helper below. It requires the DNF download command, rpm2cpio and cpio.

```sh
./bindings/mpv/prepare
./scripts/build
test -f build/engines/player.so
./build/glimpse -- "example.mp4"
```

For subsequent builds use `./scripts/build`. Keep `build/engines/` next to the executable. To build without the Nautilus service, run `./scripts/build --standalone` and launch `./build/glimpse-standalone README.md`. Optional standalone tools are built with `./scripts/build-editor`, `./scripts/build-player` and `./scripts/build-viewer3d`.

## Connect Nautilus

Run these commands **as your desktop user** from the project root. Choose one installation mode. Close any active preview first.

| Goal | Command |
| --- | --- |
| Add Glimpse to **Open With** only | `./scripts/install-local` |
| Add **Open With** and enable **Space** in Files | `./scripts/install-local --nautilus` |
| Use **Space** when GNOME Sushi is installed | `./scripts/install-local --nautilus --replace-sushi` |
| Check the per-user service and D-Bus name | `./integrations/nautilus/previewer status` |
| Remove the integration and desktop links | `./scripts/uninstall-local --nautilus` |
| Remove just the desktop links | `./scripts/uninstall-local` |

Select a local file in Files and press **Space**. Look for the red page with an eye at the top left. Press **Space** again to close. The installer uses links to this checkout and an absolute path for the service, so keep the checkout in place. Make sure `~/.local/bin` is on your session PATH for **Open With**. Default file associations stay unchanged.

**If Space still opens Sushi**, quit the preview, close Files and wait for the service to exit. Check the status command above. Glimpse refuses to take an occupied bus name or overwrite a different per-user service. The explicit override shadows the system service only for your user. To restore Sushi, remove the integration before moving the checkout, quit Files and allow about 30 seconds for the resident process to exit. Log out and back in if the session bus still uses the previous provider.

## Controls

| Context | Actions |
| --- | --- |
| Preview | **← / →** or mouse side buttons to navigate, **I** or click the title for file information, **F11** for full screen, **Esc** to back out |
| Open externally | **Ctrl+O** to choose an app, **Enter** for the default app outside playback and input fields |
| Image | Wheel or **+ / −** to zoom, drag to pan, **0** to fit, **1** for actual size, **H** to hide controls |
| PDF | Scroll across pages, **Ctrl+wheel** to zoom, **Page Up / Down** to step, drag the scrollbar or type a page number and press **Enter** |
| Text | **Ctrl+E** to edit or return to preview, **Ctrl+F** to find, **Ctrl+H** to replace, **Ctrl+S** to save, **Ctrl+Shift+S** to save a copy. Space types normally while editing |
| Media | **Enter** or **K** toggles playback in Glimpse. Use the menu for volume, speed, audio and embedded subtitles |
| 3D | Drag to orbit, **Shift+drag** or right-drag to pan, wheel to zoom, **0** to reset, **F** for wireframe |

## Tested formats

These checks combine manual trials and generated fixtures on Fedora 44. Graphical automation runs under a private Mutter compositor and D-Bus session. The test machine used an Intel Core Ultra 5 125H with Intel Arc graphics, Mutter 50.6, Nautilus 50.4 and Sushi 50.0.

| Area | What was exercised | Scope |
| --- | --- | --- |
| PDF | Single pages, a 23-page document including a jump to page 19, scrolling across page boundaries and a 100-page synthetic report | Poppler renders on demand. Links and forms are inactive |
| Large CMYK PDF | Opened a 78.8 MB single-page print poster and reopened it from memory | The fast Ghostscript path uses Bubblewrap. Colors can differ from an ICC print proof. Poppler is the fallback |
| Text editor | UTF-8, Blood syntax, a 10,000-line file, selection, clipboard, Unicode find and replace, undo, redo, save, save a copy, conflict detection and simulated disk-full failure | Preserves BOM, CRLF and file mode. Above 1 MiB only the first 64 KiB are previewed. The native save dialog itself was not automated |
| Images | PNG and JPEG, zoom, pan, fit, actual size and glass alignment | 32 MiB encoded, 16 megapixels and 16,384 pixels per side |
| Video and audio | H.264/AAC MP4, VP8/Opus WebM, FFV1 MKV with two PCM tracks and SRT, FLAC and WAV | Automated playback used a silent audio sink. Codec availability depends on the local mpv build |
| 3D | GLB, glTF, OBJ and STL, textured triangles, orbit, pan, zoom, wireframe and reset. The screenshot uses a generated 245,760-triangle mesh | OpenGL renderer with a 250,000-triangle import ceiling |
| Other documents | Markdown, CSV, JSON, ZIP, TAR, gzip-compressed TAR and font specimens | Read-only text, archive listings without extraction and font samples without installation |
| Desktop | Space in Files, navigation between text, PNG, MP4 and GLB, **Open With**, service conflict handling, removal and return to Sushi | Flatpak and Dolphin are experimental. Native Windows and macOS ports are unavailable |

## Architecture

[Blood](https://blood-lang.org/) owns the application flow, selection, plugin decisions, motion and glass rendering logic. Native C bindings connect it to GTK4, GIO, Cairo, OpenGL and format libraries. The [workspace](workspace.blood) groups the local packages. [package.lock](package.lock) pins the external motion dependency.

| Path | Responsibility |
| --- | --- |
| [apps/glimpse](apps/glimpse) | Entry point, selection controller and preview presentation |
| [apps](apps) | Standalone editor, player and 3D viewer entry points |
| [packages](packages) | Shared file types, navigation, image geometry, editor logic, player controls, motion, plugin SDK and manager |
| [plugins](plugins) | Built-in Blood adapters for text, images, audio, video and models |
| [pkg/liquid-glass](pkg/liquid-glass) | Reusable Blood material with separate GTK and GPU adapters for lenses, controls and interaction states |
| [bindings/gtk](bindings/gtk) | Window, background loader, canvas, metadata panel and native module loading |
| [bindings](bindings) | Document readers, editor, libmpv, model import and rendering, and the extension host |
| [integrations](integrations) | Nautilus D-Bus bridge and experimental Dolphin action |
| [tests](tests) · [scripts](scripts) · [packaging](packaging) | Isolated desktop tests, benchmarks, builds and Fedora packaging |

A file arrives from the command line or Nautilus. The loader inspects the file off the GTK thread. Blood selects the preview using its type and signature. The host discards late results from previous selections. Native engines live in the application process. Optional local extensions run separately. The [example extension](examples/extensions) shows how to write one in Blood.

## Recreate the gallery

After setup, run the following from the repository root. [Dusk.blood](examples/gallery/art/Dusk.blood) paints the landscape pixel by pixel. [Trefoil.blood](examples/gallery/art/Trefoil.blood) generates the vertex positions and normals. ImageMagick encodes the PNG and a small Python script adds triangle indices and the GLB container.

```sh
mkdir -p build/gallery/demo
(cd examples/gallery && ../../scripts/blood build --release gallery.main -o ../../build/gallery/art)
cp examples/gallery/art/Dusk.blood build/gallery/demo/
build/gallery/art | magick ppm:- -strip build/gallery/demo/Dusk.png
build/gallery/art trefoil | python3 examples/gallery/pack.py > build/gallery/demo/Trefoil.glb
./build/glimpse build/gallery/demo/Dusk.blood
```

Press **Ctrl+E** to edit the code. Return to preview mode and press **Right** to see the picture, then **Right** again to orbit the model.

## Verification

The graphical suites additionally use Mutter, D-Bus, PyGObject, ImageMagick, FFmpeg with libx264 and a working graphics driver.

```sh
BLOOD_CC="$PWD/scripts/gtk-cc" ./scripts/blood test --release
./scripts/blood check
./scripts/blood lint
./bindings/gtk/loader/tests/run.sh
./bindings/formats/tests/run.sh
./bindings/editor/tests/run
./bindings/models/view/tests/run
./tests/desktop/nautilus-install
./tests/desktop/entry
./integrations/nautilus/test-wayland
```

## Source and credits

The compiler and motion package come from [Blood](https://github.com/anomalyco/blood). The [cgltf parser](bindings/models/import/cgltf.h) includes its own license notice. Glimpse has no project-wide license yet.

## Benchmarks

These measurements use generated files. The timing scripts print individual runs so you can check variance on your machine. Install Pycairo, Noto Sans and the graphical test dependencies above. The editor benchmark requires the standalone editor. The video benchmark requires the player engine and an FFmpeg build with libx264.

```sh
./scripts/build-editor
./tests/bench/preview
GLIMPSE_BENCH_FRESH=1 ./tests/bench/preview
./tests/bench/pdf --runs 10
./tests/bench/editor 5
./tests/bench/video
GLIMPSE_BENCH_HANDOFF=1 ./bindings/gtk/canvas/tests/run
```

The desktop probe uses an isolated Wayland session and the same D-Bus calls as Nautilus. It alternates the 100-page PDF and the 10,000-line UTF-8 file. Each file gets one warm-up and ten reopens in the same process. Timing starts at `ShowFile` and ends at GTK’s first `after-paint` for the requested content. Page navigation starts with a virtual keypress. The probe reads a page ID embedded in the displayed texture to confirm the destination before recording the frame. These times exclude physical monitor scanout.

### Nautilus preview protocol

The fresh-process test starts the clock before launching the service, polls D-Bus readiness every 10 ms and ends after the first content paint. It alternates builds for five launches each after one warm-up per file and build. Filesystem and shader caches remain warm. This excludes starting Nautilus itself.

For repeated opens we ran both builds in both orders, with 20 samples per operation and build. PageDown moves from page 1 to 11 and PageUp returns to page 1.

| Operation | Baseline median (max), ms | Optimized median (max), ms |
| --- | ---: | ---: |
| Launch preview service and show PDF | 362.99 (534.90) | 383.57 (459.36) |
| Launch preview service and show text | 376.91 (390.63) | 340.39 (395.43) |
| Reopen PDF | 53.29 (118.98) | 53.97 (104.46) |
| PageDown to painted page | 19.16 (44.38) | 22.75 (38.74) |
| PageUp to painted page | 22.69 (45.29) | 16.49 (46.69) |
| Reopen text | 33.23 (78.30) | 33.36 (75.73) |

PDF startup took 20.58 ms longer at the median. Text startup improved by 36.52 ms. Reopening changed little. Forward navigation took 3.59 ms longer at the median, while going back saved 6.20 ms. Frame timing varies across runs. These results do not establish sustained 100 Hz navigation.

### Standalone editor

The input has 10,000 UTF-8 lines with LF separators (649,999 bytes). Each version ran in five new processes after one warm-up, on a private 1280 × 720 Mutter display. Times include GTK painting. The test verifies the saved bytes on every run.

| Operation | Baseline median (max), ms | Optimized median (max), ms |
| --- | ---: | ---: |
| Launch to first paint | 366.00 (469.26) | **173.12 (317.08)** |
| Ctrl+End to visible caret | 205.85 (211.55) | **20.98 (26.89)** |
| Type one character | 16.64 (28.91) | 17.96 (18.76) |
| Ctrl+S to saved state | 18.73 (32.88) | 17.91 (25.38) |

The standalone editor uses Cairo by default and reuses the validated file contents. Long jumps move the viewport directly to the document boundary. Opening improved 2.11× and jumping to the end improved 9.81×. Typing took 1.32 ms longer at the median.

### PDF rendering

The synthetic 100-page report is 691,177 bytes with text, tables and vector charts. Output is 1190 × 1684 pixels. The loader test alternated ten paired runs after warm-up on logical CPU 4, with warm filesystem caches. Each page carries a machine-readable number checked outside the timed interval. These are **renderer timings**. They exclude UI painting and prefetch.

| Operation | Samples per build | Baseline median (max), ms | Optimized median (max), ms |
| --- | ---: | ---: | ---: |
| Open document and render first page | 10 | 85.894 (114.042) | 86.561 (95.536) |
| Uncached page jumps | 100 | 24.713 (52.774) | 23.631 (54.919) |
| Page 100 alone | 10 | 19.184 (47.286) | 28.162 (43.316) |
| Return to recently rendered pages | 40 | 30.270 (46.905) | **0.005 (0.014)** |

The renderer retains up to four pages within a 32 MiB texture budget per open document. It shares immutable pixels with GTK. Recently visited pages benefit most. First-page time stayed close to baseline and the median for page 100 increased. Returning a cached texture in microseconds does not imply a frame can reach the screen that quickly.

A separate canvas test timed the transfer of identical page pixels to GTK in 20 pairs. Sharing the existing texture reduced the median from 3.366 ms to 0.003 ms. This isolates the copy avoided during setup. It excludes decoding and display.

### UHD video

The generated MP4 contains 480 H.264 frames at 3840 × 2160, 60 fps, 141.17 Mbit/s, eight seconds, no audio. Each engine ran with a fresh profile on a private 1280 × 720, 100 Hz Mutter display. Times start at `ShowFile` for opening. Seeking drives the position slider to 6, 1, 5, 2 and 6 seconds and waits for playback progress beyond the requested position. This measures player feedback, not monitor presentation.

| Operation | Baseline ms | Optimized ms |
| --- | ---: | ---: |
| First request to player UI, one run | 1,800.67 | 1,581.64 |
| First request to first mpv frame, one run | 2,965.08 | 2,200.58 |
| Reopen to player UI, median (max) | 5.56 (6.79) | 6.45 (10.95) |
| Reopen to first mpv frame, median (max) | 365.81 (427.72) | **36.69 (371.07)** |
| Seek to playback progress, median (max) | 112.84 (1,165.32) | **36.73 (212.80)** |

Glimpse closes the file and keeps one stopped renderer for up to 2.5 seconds. The five reopens waited 250 ms each. First-frame times after the change were approximately 371, 215, 26, 34 and 37 ms. The median gain of 9.97× depends on rapid reuse. The first request still took over two seconds. The integration test checks file closure, cache expiry and playback state after reuse.
