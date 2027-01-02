# Relay rendering and idle memory

Relay uses the same [Ruin application](../apps/relay/main.rj), database and compiler in these runs. The changes are in the [X11](../apps/native/x11.c) and [SDL](../apps/native/sdl.c) adapters. They have no effect on ordinary Ruin executables or the GTK package.

## Results

Median of five runs in [the same Linux job](https://github.com/Futuxe/ruin/actions/runs/53270035936/job/164968256500). Compare the [0.5.1 reference](https://github.com/Futuxe/ruin/tree/e49ef706df5206ba77294b435ec8d4e41c11c6a3) and [updated adapters](https://github.com/Futuxe/ruin/tree/c80852e8ad5bac1590addc20ca00e5a699c23b51). [Raw data](relay.json) includes samples, frame digests and the separate short conversation tests.

The shared Ubuntu 24.04 runner reported AMD EPYC 9V74, Linux 7.0.0 x86-64, GCC 13.3.0, Python 3.12.3, Xft 2.3.6, SDL 2.30.0 and SQLite 3.45.1. Make built Ruin as C++17 with `-O2`. Both builds used that executable with `--speed` and GCC C11 `-O3`.

| Renderer | Visible ms | Typing CPU ms | Scrolling CPU ms | Idle CPU ms | Executable bytes |
| --- | ---: | ---: | ---: | ---: | ---: |
| X11 before | 35.537 | 17.913 | 3.939 | 0.000 | 36,768 |
| X11 current | 34.917 | 3.372 | 1.230 | 0.000 | 36,800 |
| SDL OpenGL before | 111.207 | 694.013 | 89.782 | 0.000 | 32,296 |
| SDL OpenGL current | 110.387 | 358.165 | 77.276 | 0.000 | 36,672 |
| SDL software current | 36.433 | 44.130 | 10.144 | 0.000 | 36,672 |

| Renderer | Loaded RSS KiB | Loaded private KiB | Empty RSS KiB | Empty private KiB | Peak KiB |
| --- | ---: | ---: | ---: | ---: | ---: |
| X11 before | 8,856 | 4,328 | 8,916 | 4,340 | 8,916 |
| X11 current | 8,928 | 4,356 | 8,936 | 4,356 | 8,936 |
| SDL OpenGL before | 126,360 | 77,224 | 127,220 | 78,084 | 127,220 |
| SDL OpenGL current | 125,112 | 76,008 | 125,596 | 76,508 | 125,596 |
| SDL software current | 17,196 | 8,648 | 17,564 | 9,016 | 17,564 |

- X11 used 81% less client CPU during typing and 69% less during scrolling. Loaded RSS increased 72 KiB, within the observed variation. The executable grew by 32 bytes. There is no demonstrated memory saving for X11.
- SDL OpenGL used 48% less CPU for typing and 14% less for scrolling. Loaded RSS decreased by 1,248 KiB and empty-channel RSS by 1,624 KiB. Switching to an empty channel still did not reduce RSS below the initial loaded value. The executable grew by 4,376 bytes.
- The largest memory difference came from changing rendering paths. The current SDL binary used 16.8 MiB loaded with SDL software rendering and 122.2 MiB with OpenGL through software Mesa. Both ran on the CPU. X11 used 8.7 MiB, with wrapping and editing behavior distinct from SDL. Physical GPU performance, Wayland and power use were not measured.
- No idle CPU time was observed in the one-second samples. The event loops already waited for input before these changes. The small startup differences between revisions do not establish an improvement.

## What changed

- X11 keeps the existing pixmap. A normal edit repaints and copies the composer rectangle. Exposure copies the saved image. For scrolling, each row has a 16-bit count of the groups used by the existing UTF-8 wrapping routine. The 160 extra bytes let the adapter skip offscreen text while retaining the same scroll extent.
- SDL keeps a maximum of 256 preview bytes per message. The array shrank from 163,920 to 20,560 bytes. SQLite still receives the full message, and the adapter checks length and embedded NULs before taking the prefix. The 140 KiB reduction is static capacity. Resident memory depends on which pages have been touched.
- SDL rasterizes a bounded preview and uploads the visible pixels from a borrowed view of the surface. Textures follow the visible rows across wheel events. Width changes invalidate affected labels. Hidden row textures are destroyed on repaint. A driver or allocator can keep freed memory. Printable keys repaint on text input, avoiding a redundant frame on keydown.
- Acceleration remains the default. `SDL_RENDER_DRIVER=software` explicitly selects SDL's CPU renderer and asks for a software window framebuffer. This is a separate choice for systems where loading a graphics driver costs more than the work it saves. See the [SDL driver](https://wiki.libsdl.org/SDL2/SDL_HINT_RENDER_DRIVER) and [framebuffer](https://wiki.libsdl.org/SDL2/SDL_HINT_FRAMEBUFFER_ACCELERATION) settings.

## Method and correctness

[The benchmark](relay.py) uses a private Xvfb display. Each variant has a warm-up followed by five fresh processes. Reference and current launch order alternates within each backend. The optional SDL software mode runs separately at the end. Each process receives a fresh SQLite database with 79 messages of 2,043 bytes each. A multibyte character crosses the preview limit. This deliberately stresses the renderer. Short conversations can behave differently.

1. Find and focus the visible window and verify its title and count. This startup time includes polling and excludes any guarantee that the display has presented the first frame.
2. Let rendering settle and sample the loaded process. Measure process CPU for one second without input. A zero is an observation within that interval.
3. Type 88 ASCII characters with `xdotool type --delay 12`, then send 18 wheel steps with `--delay 8`. Each CPU interval ends after an 80 ms sample with less than 1 ms CPU. Results include all client threads, including software rendering. They exclude the input tool and X server. Input pacing and settling make these CPU measurements unsuitable for estimating wall-clock latency or frames per second.
4. Click the empty Ideas channel and sample memory again. Return to General, submit the draft, verify 80 messages, check the exit code and compare all stored rows byte for byte. Clicks avoid a bug in the old SDL adapter where Ctrl+1 could insert a digit. [The integration test](../apps/test_relay.py) and [SDL checks](../apps/test_sdl.c) exercise that shortcut separately, including typing a real digit afterwards.

The process clock comes from `clock_getcpuclockid`. Loaded and empty RSS come from Linux `smaps_rollup`. Private memory sums private clean and dirty pages. Peak RSS uses `VmHWM` before quitting. Kernel accounting and sampling differ, so small discrepancies are possible. RSS excludes X server buffers and dedicated GPU memory. File sizes exclude shared libraries.

Warm-ups capture the client area using `xwd` at launch, after typing, after scrolling, at 1080×750 and 720×460, in the empty room and after posting. Only warm-ups resize the window. The test hashes RGB pixels without the unused fourth byte. It checks SDL OpenGL against the old OpenGL build. The software renderer can round colors differently and has no equivalent old mode.

X11 draws no count inside the client. The newest 12 long messages cover all tested viewports. The reference uses those same rows to keep distant cards within the [X11 coordinate range](https://www.x.org/docs/X11/xlib.pdf#page=145). With the full history, the original X11 code sent offscreen rectangles whose coordinates wrapped back into the narrow window after posting. The new image must match the short reference at all seven checkpoints. Both timed builds use the full history.

## Reproduce

Use a clean checkout with Git history. Install the [Linux desktop dependencies](../apps/README.md) plus `xvfb xauth xdotool x11-apps libgl1-mesa-dri`. Run from the repository root. The [Linux job](../.github/workflows/apps.yml) also runs the interactive app checks and the SDL texture tests.

```sh
export CC=gcc CXX=g++
make -j2
python3 apps/build.py relay-light
python3 apps/build.py relay-gpu
mkdir build/relay-old
git archive e49ef706df5206ba77294b435ec8d4e41c11c6a3 apps | tar -xf - -C build/relay-old
cp ruin build/relay-old/
(cd build/relay-old && python3 apps/build.py relay-light && python3 apps/build.py relay-gpu)
SDL_VIDEODRIVER=x11 SDL_RENDER_DRIVER=opengl LIBGL_ALWAYS_SOFTWARE=1 \
  xvfb-run -a python3 -m bench.relay --before build/relay-old/build --software
```
