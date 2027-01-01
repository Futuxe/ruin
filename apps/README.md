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

### GTK window

Install `pkg-config libgtk-3-dev libsqlite3-dev` on Debian or Ubuntu. GTK provides native text editing, selection and clipboard support, and can use a Wayland display.

```sh
python3 apps/build.py relay
./build/relay "$HOME/relay.db"
```

Both configurations use [the same event loop](relay/main.rj), [SQL](relay/storage.rj) and [window API](relay/window.rj). The [light window](native/x11.c) uses Xlib and Xft and blocks on X events. It has basic end-of-line editing and mouse-wheel scrolling, with limited input method support, no clipboard integration and no accessibility bridge. The [GTK window](native/window.c) waits for GTK events. The database code binds user input as parameters. Up to 80 messages appear newest first from the last 512 in a channel. Search ignores ASCII case. A channel can grow on disk beyond the visible history.

| Action | Control |
| --- | --- |
| Post a message | Enter in the composer, or Post |
| Search the current channel | Ctrl+F, then type |
| Clear search and return to the composer | Escape |
| Switch channel | Ctrl+1, Ctrl+2 or Ctrl+3, or click a channel |
| Quit | Ctrl+Q or close the window |

The composer draft and filter follow you between channels. Posting clears both. GTK bounds messages to 512 characters and searches to 128 characters. The light client limits the same fields to 2,048 and 512 UTF-8 bytes respectively. Writes are synchronous. If the database is locked, the application reports the failure and keeps the draft.

## Tempo

[Tempo](player/main.rj) plays local files through [GStreamer and GTK](native/player.c). Install `pkg-config libgtk-3-dev libgstreamer1.0-dev gstreamer1.0-plugins-base gstreamer1.0-plugins-good`, a suitable audio output plugin and any decoders for your own files. For example, on a PulseAudio-compatible desktop install `gstreamer1.0-pulseaudio`.

```sh
python3 apps/build.py player
./build/player "/path/to/first.wav" "/path/to/second.ogg"
```

Space toggles play and pause. Left and Right change tracks. Drag the slider for volume. Escape closes the window. Manual navigation wraps. Reaching the end of the last track closes the player. A missing file leaves controls available to retry or change tracks. The test uses silent PCM and a synchronized fake output sink. It does not check physical audio output. There is no streaming service integration, catalog or DRM support.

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

The [Linux workflow](../.github/workflows/apps.yml) installs the required packages on a disposable runner. For the UI tests install Xvfb, xauth and xdotool. Use a private virtual display because the tests send keyboard events.

```sh
GDK_BACKEND=x11 xvfb-run -a python3 apps/test_relay.py
xvfb-run -a python3 apps/test_relay.py --light
GDK_BACKEND=x11 xvfb-run -a python3 apps/test_player.py
```

See [measurements and limitations](../bench/desktop.md) for memory, startup, CPU and file sizes. The desktop adapters and package recipes have not been tested on macOS or Windows.
