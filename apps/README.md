# Native application examples

Run these commands from the repository root after [building Ruin](../README.md). The example integrations are tested on Linux. Ruin handles application logic, control flow and data policy. Explicit C adapters handle toolkit and library calls. They can allocate memory or create threads independently of Ruin. The desktop builds require a graphical session.

## Relay

[Relay](relay/main.rj) is a local message journal with General, Ideas and Music channels. It supports posting, recent history and search. SQLite persists messages in an unencrypted file on your machine. It has no accounts, network synchronization or remote messaging. Choose a new database path. The default is `relay.db` in the working directory. Use `:memory:` for a disposable database.

### Light X11 window

On Debian or Ubuntu, install `pkg-config libx11-dev libxft-dev libsqlite3-dev`. Use a desktop with X11 or XWayland. On current Nixpkgs, the suggested development shell is `nix-shell -p gcc gnumake python3 pkg-config sqlite libx11 libxft`. NixOS is outside the automated test matrix.

```sh
make -j2
python3 apps/build.py relay-light
./build/relay-light "$HOME/relay.db"
```

The X11 adapter keeps one server-side back buffer. Editing a draft updates only the composer. It tracks message lengths to skip offscreen text when scrolling and copies the saved image when the window is exposed. Search and channel changes still load the results from SQLite.

### Accelerated SDL window

On Debian or Ubuntu install `pkg-config libsdl2-dev libsdl2-ttf-dev libsqlite3-dev fonts-dejavu-core` and a graphics driver. On NixOS try `nix-shell -p gcc gnumake python3 pkg-config sqlite SDL2 SDL2_ttf fontconfig` and set `RUIN_FONT="$(fc-match -f '%{file}' sans)"` in the environment. Other systems can set `RUIN_FONT` to a readable TrueType font. Only the Linux SDL path has automated coverage. Packaging currently covers GTK and X11.

```sh
python3 apps/build.py relay-gpu
./build/relay-gpu "$HOME/relay.db"
```

The [SDL adapter](native/sdl.c) requests an accelerated renderer by default and prints its driver to stderr. If initialization fails, check the font and graphics driver or build `relay-light`. SDL can report an accelerated API even when Mesa runs it on the CPU. The Linux workflow explicitly tests software OpenGL. Check the [display measurements](../bench/features.md) before choosing a backend.

For machines using software OpenGL, try SDL's CPU renderer with the same executable.

```sh
SDL_RENDER_DRIVER=software ./build/relay-gpu "$HOME/relay.db"
```

Check for `Relay renderer software` on stderr. In this mode Relay asks SDL to disable 3D framebuffer acceleration. An explicit `SDL_FRAMEBUFFER_ACCELERATION` environment setting takes priority. Leave `SDL_RENDER_DRIVER` unset to restore the accelerated default. The software renderer costs CPU for drawing, and blending may differ slightly. Measure on your own display before choosing.

The window blocks for events while idle. It caches up to 32 visible row textures and ten interface labels. Overlapping rows keep their textures while scrolling. It releases hidden textures on the next paint, though the allocator and graphics driver may retain memory. The adapter stores at most 256 bytes per row preview, clipped at UTF-8 boundaries. It renders that preview into a temporary surface and uploads only the visible width. Editing shows the end of the field. Longer messages stay in SQLite. Input supports appending, code-point backspace, Tab to change focus and mouse-wheel scrolling. It has no clipboard, selection, full input method editor or accessibility bridge.

### GTK window

Install `pkg-config libgtk-3-dev libsqlite3-dev` on Debian or Ubuntu. GTK provides native text editing, selection and clipboard support, and can use a Wayland display.

```sh
python3 apps/build.py relay
./build/relay "$HOME/relay.db"
```

All three configurations use [the same event loop](relay/main.rj), [SQL](relay/storage.rj) and [window API](relay/window.rj). The [light window](native/x11.c) uses Xlib and Xft and blocks on X events. It has basic end-of-line editing and mouse-wheel scrolling, with limited input method support, no clipboard integration and no accessibility bridge. The [GTK window](native/window.c) waits for GTK events. The database code binds user input as parameters. Up to 80 messages appear newest first from the last 512 in a channel. Search ignores ASCII case. A channel can grow on disk beyond the visible history.

| Action | Control |
| --- | --- |
| Post a message | Enter in the composer, or Post |
| Search the current channel | Ctrl+F, then type |
| Clear search and return to the composer | Escape |
| Switch channel | Ctrl+1, Ctrl+2 or Ctrl+3, or click a channel |
| Quit | Ctrl+Q or close the window |

The composer draft and filter follow you between channels. Posting clears both. GTK bounds messages to 512 characters and searches to 128 characters. The X11 and SDL clients limit the same fields to 2,048 and 512 UTF-8 bytes respectively. Writes are synchronous. If the database is locked, the application reports the failure and keeps the draft.

## Tempo

[Tempo](player/main.rj) plays local files through [GStreamer and GTK](native/player.c). Install `pkg-config libgtk-3-dev libgstreamer1.0-dev gstreamer1.0-plugins-base gstreamer1.0-plugins-good`, a suitable audio output plugin and any decoders for your own files. For example, on a PulseAudio-compatible desktop install `gstreamer1.0-pulseaudio`.

```sh
python3 apps/build.py player
./build/player "/path/to/first.wav" "/path/to/second.ogg"
```

Space toggles play and pause. Left and Right change tracks. Drag the slider for volume. Escape closes the window. Manual navigation wraps. Reaching the end of the last track closes the player. A missing file leaves controls available to retry or change tracks. The test uses silent PCM and a synchronized fake output sink. It does not check physical audio output. There is no streaming service integration, catalog or DRM support.

## Stream

[Stream](stream/main.rj) is a small nonblocking TCP client using [POSIX sockets or Winsock](native/tcp.c). It accepts a numeric IPv4 or IPv6 address, a decimal port and one nonempty argument up to 16 KiB. It sends the argument as bytes without a terminator. It copies at most 1 MiB of response chunks to stdout until the peer closes. Ten successive 500 ms polls without progress end the exchange. A failure can leave partial output. Use a test server that closes after replying.

```sh
python3 apps/build.py stream
python3 -m unittest discover -s tests -p test_tcp.py -v
```

This adapter needs no pkg-config packages. Windows adds `--link ws2_32`. To reuse it, put [tcp.rj](stream/tcp.rj) under your entry directory, import it and pass `--native apps/native/tcp.c`. This is plaintext TCP without DNS, authentication or encryption. Use [Batch](#batch) for HTTPS. The interface covers client sockets only. It does not provide asynchronous file operations, a server or a background event loop.

| Call | Contract |
| --- | --- |
| `tcp_open()` | Initialize once on the event-loop thread. False if already open or unavailable |
| `tcp_start(slot, address, port)` | Start a connection in a free slot 0–15. True means started. Wait for write readiness to confirm completion |
| `tcp_wait(slot, writing, ms)` | Wait for that socket, up to 60000 ms. True for writing, false for reading. Return 1 when ready, 0 when there is no progress, −1 on failure. Zero ms polls immediately |
| `tcp_write(slot, src, offset, n)` | Send a checked subrange. Advance the offset by the positive count and retry any remainder |
| `tcp_read(slot, dst)` | Receive into a nonempty caller buffer. A positive count is valid data and −2 means EOF |
| `tcp_close(slot)` | Cancel or release a connection. Safe to repeat |
| `tcp_shutdown()` | Close every slot and release socket support |

Use a single owner thread. For a GUI, poll with zero timeout at scheduled opportunities and handle each ready socket with bounded work. A positive timeout can block the caller. Reads and writes return 0 for no progress, including a pending connection, and −1 for errors. Close on error. Keep payloads in your own buffers and service partial operations. Each occupied slot holds one socket with OS-managed buffers. On POSIX a descriptor outside `FD_SETSIZE` fails at setup.

## Fetch

[Fetch](fetch/main.rj) uses [libcurl](native/http.c) 7.85+ for one synchronous HTTP or HTTPS GET. Install `pkg-config libcurl4-openssl-dev` and a CA certificate bundle on Debian or Ubuntu. Use an endpoint you trust.

```sh
python3 apps/build.py fetch
./build/fetch https://example.com/
python3 apps/test_fetch.py
```

Successful 2xx responses are written to stdout as raw bytes. Redirects, embedded credentials, non-HTTP protocols, non-2xx statuses and responses larger than 32,768 bytes fail. The adapter uses default TLS verification, a four-second connection timeout and a twelve-second total timeout. Proxies and certificate settings can depend on the host. The test uses only an ephemeral loopback server. Avoid blocking network calls on a GUI event loop.

## Build and verification

[build.py](build.py) invokes pkg-config for system include and library paths, then the local compiler with `--speed` and explicit [native flags](../docs/native.md). Add `--force` when replacing a previously built application. No download or package installation runs during the build.

The [Linux workflow](../.github/workflows/apps.yml) installs the required packages on a disposable runner. For the UI tests install Xvfb, xauth, xdotool, x11-apps, libgl1-mesa-dri and the development packages for all three Relay configurations. Use a private virtual display because the tests send keyboard events.

```sh
GDK_BACKEND=x11 xvfb-run -a python3 apps/test_relay.py
xvfb-run -a python3 apps/test_relay.py --light
SDL_VIDEODRIVER=x11 SDL_RENDER_DRIVER=opengl LIBGL_ALWAYS_SOFTWARE=1 xvfb-run -a python3 apps/test_relay.py --gpu
GDK_BACKEND=x11 xvfb-run -a python3 apps/test_player.py
```

For the long-history rendering check, run the following after building both `relay-light` and `relay-gpu`. The optional `--before DIR` argument takes a directory of 0.5.1 binaries for paired measurements. The [Linux job](../.github/workflows/apps.yml) also runs the SDL texture lifecycle checks in `test_sdl.c`.

```sh
SDL_VIDEODRIVER=x11 SDL_RENDER_DRIVER=opengl LIBGL_ALWAYS_SOFTWARE=1 \
  xvfb-run -a python3 -m bench.relay --software
```

See [measurements and limitations](../bench/desktop.md) for memory, startup, CPU and file sizes. For platform-specific archive checks see the packaging section below.

## Batch

[Batch](batch/main.rj) uses the [libcurl multi API](https://curl.se/libcurl/c/libcurl-multi.html) through a separate [adapter](native/multi.c). Install the same dependencies as Fetch. Submit one to eight URLs. The client overlaps transfers, checks every result, then concatenates successful response bodies in argument order without separators. Use `--serial` before the URLs to wait for each before starting the next. The same protocol, redirect, credential and size limits apply as in Fetch. The example fails a batch if a transfer fails. It has no retry or persistent cache.

```sh
python3 apps/build.py batch
python3 apps/build.py batch-check
python3 apps/test_batch.py
./build/batch https://example.com/ https://example.org/
```

To reuse the API, place [network.rj](batch/network.rj) under your entry file's directory and compile with `apps/native/multi.c` and libcurl. Use one client on one thread. Pump the client from your event loop. There is no implicit background progress. Some libcurl builds can block during DNS resolution. Use a build with an asynchronous resolver for a responsive GUI. The client owns up to 32,768 response bytes per occupied slot plus libcurl state. An adapter call copies a completed response into your own byte buffer. Explicitly release slots to bound retention.

| Call | Behavior |
| --- | --- |
| `net_open()` | Initialize a single client. False if already open or initialization fails |
| `net_start(slot, url)` | Enqueue a GET in an unused slot numbered 0 through 7. Check the returned bool |
| `net_poll(ms)` | Drive transfers and report newly completed requests as i64. Zero timeout requests immediate progress. A positive value up to 12000 allows a wait for activity. A negative result indicates an error |
| `net_status(slot)` | 0 pending, positive HTTP code on completion, -1 transfer error or unused slot, -2 oversized response |
| `net_read(slot, dst)` | Copy one complete 2xx response. Returns byte count or -1 without partial output |
| `net_cancel(slot)` | Cancel or release one occupied slot. Return true on success. The slot is reusable |
| `net_close()` | Cancel outstanding work, release all responses and shut down. Safe to repeat |

The four-way loopback test refuses to send any response until all four requests arrive. It also checks ordered binary output, response caps, failures, credentials in URLs, cancellation, reuse and repeated shutdown.

## Package Relay

Build on the destination OS. Run `python3 apps/package.py` from the repository root after building the compiler. This creates a host-specific archive under `build/`, extracts it into a second directory, verifies the executable digest and runs `--self-test` against SQLite in memory. Move an existing archive aside before packaging again.

| Host | Dependencies and command | Output and data |
| --- | --- | --- |
| Linux | Install the GTK or X11 packages above. Pass `--light` for X11 | Extract the tar.gz and run `Relay/Relay`. Data in `$XDG_DATA_HOME/ruin-relay` or `~/.local/share/ruin-relay` |
| macOS | Install `brew install gtk+3 pkgconf sqlite`. Run `PKG_CONFIG_PATH="$(brew --prefix sqlite)/lib/pkgconfig" python3 apps/package.py` | Extract the tar.gz containing Relay.app. Data in `~/Library/Application Support/RuinRelay` |
| Windows | In MSYS2 UCRT64 install `mingw-w64-ucrt-x86_64-gtk3`, `mingw-w64-ucrt-x86_64-sqlite3` and `mingw-w64-ucrt-x86_64-pkgconf`. Run `python apps/package.py` | Unzip and run Relay.cmd with the matching UCRT64 DLLs on PATH. Data in `%LOCALAPPDATA%\RuinRelay` |

The launchers open an unencrypted history.db in the user's data directory. These unsigned development archives require compatible system libraries, themes and a graphical session. The manifest identifies the linked development package versions and the executable SHA-256. It does not bundle the dependencies or authenticate the publisher. The archive test exercises startup, library loading and database operations. Automated graphical interaction runs only on Linux under Xvfb.
