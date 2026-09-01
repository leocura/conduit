# CLAUDE.md

Operating manual for agents working in this repo. Read this before touching code.

## What this repo is

A **personal fork** of [kdeconnect-kde](https://invent.kde.org/network/kdeconnect-kde) (KDE Connect
desktop, Qt6/KF6, C++20). We are adding **`audiostream`** - a low-latency bidirectional audio link
between the desktop and a paired device, as an alternative to SoundWire.

- `origin` -> `https://github.com/leocura/speed.git` (private, standalone - not a GitHub fork)
- `upstream` -> `https://invent.kde.org/network/kdeconnect-kde.git` (read-only, for syncing)
- work branch -> `speed/audio-stream`

### Do not submit anything from this fork upstream

The upstream [`AGENTS.md`](AGENTS.md) and [`CONTRIBUTING.md`](CONTRIBUTING.md) prohibit
AI-engineered merge requests, and say autonomous agents must exclude KDE Connect projects from
their contribution targets. Those files are upstream's, kept as-is. They bind *contributions to
upstream*, not local work in this fork - but the consequence is firm:

**Never run `git push` to `upstream`, never open a merge request on invent.kde.org, never post to
KDE bug trackers or mailing lists.** Pushing to `origin` is fine when the user asks. If a change
here turns out to be genuinely upstreamable, the user rewrites and submits it as a human, on their
own.

## Build, run, test

```bash
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug -DBUILD_TESTING=ON
```

```bash
cmake --build build
```

```bash
ctest --test-dir build --output-on-failure
```

Do **not** `sudo make install`. Run the built binaries in place:

```bash
QT_PLUGIN_PATH=$PWD/build/bin ./build/bin/kdeconnectd
```

**`QT_PLUGIN_PATH` is mandatory, not an optimisation.** The distro `kdeconnect` package has been
removed from this machine, so `/usr/lib/qt6/plugins/kdeconnect/` does not exist. Without the
variable the daemon starts fine and loads **zero** plugins, with no error that says so. If a device
pairs but has no features, this is why.

`PluginLoader` uses `KPluginMetaData::findPlugins("kdeconnect")`, which appends the `kdeconnect`
namespace to each Qt library path - so the built plugins at `build/bin/kdeconnect/*.so` are found
via `build/bin`. ECM sets exactly this variable for the ctest suite, so it is the project's own
convention, not our invention.

No system daemon competes for the D-Bus name any more (`/etc/xdg/autostart` and
`/usr/share/dbus-1/services` entries went with the package), so `--replace` is unnecessary. Pass it
only to take over from a build-tree daemon you already started.

Pairings live in `~/.config/kdeconnect` and are shared with whatever KDE Connect ran before, so the
user's phone should already be paired. Do not delete that directory to "get a clean state" - it
throws away the pairing and the user has to re-approve on the phone.

Useful CLI:

```bash
./build/bin/kdeconnect-cli --list-devices --id-only
```

### Two daemons on one machine

The `audiostream` phase exit criteria need a second peer. Two build-tree daemons work, each with
its own D-Bus session and its own config directory:

```bash
dbus-run-session -- env XDG_CONFIG_HOME=/tmp/kdeconnect-a QT_PLUGIN_PATH=$PWD/build/bin QT_FORCE_STDERR_LOGGING=1 QT_LOGGING_RULES="kdeconnect.plugin.audiostream.debug=true" ./build/bin/kdeconnectd
```

Print `DBUS_SESSION_BUS_ADDRESS` from inside each session and set it to aim `kdeconnect-cli` or
`gdbus` at one daemon or the other.

- `QT_FORCE_STDERR_LOGGING=1` is not optional: without it Qt routes every `qCDebug` to the journal
  and the daemon's own log looks completely empty.
- Only the first daemon binds TCP 1716. The second discovers it and connects out; one link serves
  both directions, so both ends see the device.
- There is no CLI for accepting a pairing. Call `requestPairing` on one over D-Bus and
  `acceptPairing` on the other; `pairStateAsInt` returns 3 once paired.
- Calling `requestPairing` on an already paired device killed the daemon here - probably the
  pairing notification with no notification service in a bare session. Check `pairStateAsInt`
  first.
- `notificationstest` hangs in this environment for the same reason. `ctest -E notificationstest`
  is the honest way to run the suite here.
- **Only one of the two daemons reliably puts its per-device plugin objects on its bus.** Both link,
  both exchange packets, both log plugin activity - and yet
  `/modules/kdeconnect/devices/<id>/<plugin>` is often missing on one of them, and which one varies
  between runs. `kdeconnect-cli --list-available` agrees, reporting zero devices on the same side.
  Do not wait for both; probe the object path on each bus, drive whichever answers, and choose the
  session direction so that the daemon you can talk to is the end you need to measure.
- `kdeconnect-cli --list-devices` lists devices the config merely remembers. Those have no plugins
  and therefore no D-Bus objects, so the first id it prints is not necessarily one you can call.
- Per-device plugin settings live in
  `$XDG_CONFIG_HOME/kdeconnect/<device-id>/kdeconnect_<plugin>/config`, plain INI with the keys at
  the top level and no group header. Writing that file before starting the daemon is the way to
  drive a plugin's configuration from a test harness.
- `gdbus call` has no default bus. Without `--session` it fails with "No connection endpoint
  specified" even when `DBUS_SESSION_BUS_ADDRESS` is set, which reads like a bad address.
- **Every killed daemon leaves a `/tmp/kdeconnect.daemon-XXXXXX` directory behind**, holding one
  copy of whatever image was on the clipboard when it linked - the clipboard plugin syncs it
  through a `QTemporaryDir` that only unwinds on a clean exit. At 1.5 MB each, a phase of testing
  filled the 7.8 GB tmpfs on `/tmp` completely and every later run failed for reasons that looked
  nothing like a full disk. `find /tmp -maxdepth 1 -name 'kdeconnect.daemon-*' -type d | xargs rm
  -rf` between runs, with no daemon running.

### A lossy link, without root

Loss, latency and interface changes need `tc`, and `tc` needs `CAP_NET_ADMIN`. There is no
passwordless `sudo` here, but an unprivileged user namespace owns its own network namespaces and
grants the capability inside them. `netem` on a veth pair is therefore available to a plain user:

```bash
unshare -Urn -- bash -c 'ip link set lo up; unshare -n sleep 3600 & sleep 0.3; ip link add veth-a type veth peer name veth-b; ip link set veth-b netns $!; ip addr add 10.9.0.1/24 dev veth-a; ip link set veth-a up; nsenter -t $! -n ip addr add 10.9.0.2/24 dev veth-b; nsenter -t $! -n ip link set veth-b up; bash'
```

- The two ends must be in **different** namespaces. A veth pair with both ends in one namespace
  never carries the traffic: both addresses are local, so the kernel routes it through loopback and
  the qdisc is never consulted.
- Put the loss on UDP only, or the TLS control socket takes it too and a 15% run measures TCP
  rather than the media path:
  `tc qdisc add dev veth-a root handle 1: prio; tc qdisc add dev veth-a parent 1:3 handle 30: netem loss 5%; tc filter add dev veth-a protocol ip parent 1: prio 1 u32 match ip protocol 17 0xff flowid 1:3`
- `ip netns add` does not work in here: it wants to mount under `/var/run/netns`, which is not
  writable. Move a veth end by PID instead, as above.
- Namespaces isolate the network only. PipeWire, D-Bus and the filesystem are all still reachable,
  so the daemons, `ffmpeg` and `pw-record` work unchanged. Start the D-Bus session buses with
  `dbus-daemon --address="unix:path=..."` so the socket has a path you know in advance.
- The *system* bus rejects a client from inside the user namespace, so `logind`, `UPower` and
  ModemManager all log "Not connected to D-Bus server". Harmless, and not a symptom of anything.

### Audio

The sound server here is PipeWire (`pactl` talks to pipewire-pulse; there is no PulseAudio daemon).
`pw-play`, `pw-record`, `pw-cli`, `pw-link` and `pw-top` are all installed and are the fastest way
to see what the engine is doing.

```bash
./build/bin/audiostream-selftest sink --seconds 60
```

- A new sink can become the **default** the moment it appears, which sends the user's sound to the
  phone without them asking. The engine sets `node.dont-fallback`, `node.ignore-default` and a low
  `priority.session` to stop that. Check `pactl get-default-sink` before and after any change to
  the node properties.
- Nodes created with `pw_stream` belong to the client connection and disappear when the process
  dies, `SIGKILL` included. Do not load `module-null-sink` into the server instead: that survives
  the process that asked for it and is exactly the leak we do not want.
- `pw-play --target <node.name>` and `pw-record --target <node.name>` accept our node names, so a
  test does not need to look up numeric ids.
- Port names on our nodes are `<sink>:playback_FL` and `<sink>:monitor_FL` for a capture engine, and
  `<mic>:capture_FL` for a playback engine. The source node's outputs are *not* called `output_FL`.
- For a continuous signal into a node, `ffmpeg -re -f lavfi -i "aevalsrc=..." -f pulse -device
  <node.name> anything` beats looping `pw-play` over a file: no restarts, no file. Commas inside
  `between(t,a,b)` must be escaped as `between(t\,a\,b)` or ffmpeg reads them as option separators.
- To measure latency, do not close a loop from the receiving node back into the sending one: with a
  near-transparent codec the loop gain is about 1 and it sustains into a tone with no period to
  measure. Record both signals into one node instead - `pw-record --target 0 -P '{ node.name = ...
  }'` starts unlinked, then `pw-link` the sink's `monitor_FL` to one input port and the source's
  `capture_FL` to the other. The two channels are then aligned by the graph, and cross-correlating
  their level envelopes gives the latency without depending on when any process started.

## Hard rules that will break the build

`CMakeLists.txt` sets these globally. They are not style preferences - violating them is a compile
error, and the error messages are bad.

| Flag | Consequence |
|---|---|
| `QT_NO_KEYWORDS` | No `signals:`, `slots:`, `emit`, `foreach`. Use `Q_SIGNALS:`, `Q_SLOTS:`, `Q_EMIT`. |
| `QT_NO_CAST_FROM_ASCII` | No implicit `const char*` -> `QString`. Use `QStringLiteral("x")`, or `QLatin1String`/`QLatin1Char` for comparisons. |
| `QT_NO_URL_CAST_FROM_STRING` | No implicit `QString` -> `QUrl`. Use `QUrl::fromLocalFile()` / `QUrl(...)`. |
| `QT_NO_CONTEXTLESS_CONNECT` | Every `connect()` with a lambda needs a context object as 3rd arg. |

Also enforced by convention:

- **C++20**, no compiler extensions.
- **ASCII only** in source and in these docs. No em dash, no ellipsis character, no multiplication
  sign, no arrow glyphs, no smart quotes. Write `-`, `...`, `x`, `->`, `"`.
- Every new file starts with an SPDX header:
  ```cpp
  /**
   * SPDX-FileCopyrightText: 2026 <name> <email>
   *
   * SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
   */
  ```
- Headers use `#pragma once` (not include guards) in `plugins/`; `core/` still uses guards - match
  the directory you are in.
- `.cpp` files end with the moc includes:
  ```cpp
  #include "moc_myplugin.cpp"     // always, for any Q_OBJECT in a header
  #include "myplugin.moc"         // only when the file uses K_PLUGIN_CLASS_WITH_JSON
  ```
- Formatting is clang-format, enforced by a git pre-commit hook that ECM installs at configure
  time. `.clang-format` is generated by ECM and gitignored - do not create or edit it. If a commit
  is rejected, run the hook's suggested `clang-format -i` and re-stage.
- Comments are sparse in this codebase. Match that. Explain *why*, never *what*.

## Anatomy of a plugin

To add `plugins/foo/`, you need **all** of these or it silently will not load:

1. `plugins/foo/CMakeLists.txt`
   ```cmake
   kdeconnect_add_plugin(kdeconnect_foo SOURCES fooplugin.cpp)
   target_link_libraries(kdeconnect_foo kdeconnectcore Qt::DBus KF6::I18n)
   ```
2. `plugins/foo/fooplugin.h` - subclass `KdeConnectPlugin`, `Q_OBJECT`,
   `Q_CLASSINFO("D-Bus Interface", "org.kde.kdeconnect.device.foo")`, override `receivePacket()`,
   `connected()`, `dbusPath()`. Packet type constants live at the top as
   `#define PACKET_TYPE_FOO QStringLiteral("kdeconnect.foo")`.
3. `plugins/foo/fooplugin.cpp` - `K_PLUGIN_CLASS_WITH_JSON(FooPlugin, "kdeconnect_foo.json")`.
4. `plugins/foo/kdeconnect_foo.json` - `$schema` points at `../kdeconnect.schema.json`. Must declare
   `X-KdeConnect-OutgoingPacketType` and `X-KdeConnect-SupportedPacketType`. **These arrays are the
   capability handshake**: a packet type absent from `SupportedPacketType` is dropped before your
   plugin ever sees it. Only write the `Name`/`Description` keys in English - translators own the
   `Name[xx]` variants and those come from the l10n pipeline.
5. `add_subdirectory(foo)` in `plugins/CMakeLists.txt`.

`kdeconnect_add_plugin` auto-generates a logging category header for you:

- include `"plugin_foo_debug.h"`
- log with `qCDebug(KDECONNECT_PLUGIN_FOO) << ...`
- default severity is `Warning`, so enable debug output at runtime:
  ```bash
  QT_LOGGING_RULES="kdeconnect.plugin.foo.debug=true" ./build/bin/kdeconnectd --replace
  ```

Optional: `kdeconnect_foo_config.qml` for the settings UI, `README` describing the packet format.

## Protocol facts you need

`NetworkPacket` is JSON over the paired TLS control socket, one packet per line. Body contents are
private to the plugin pair.

A packet can carry a binary payload. The sender attaches a `QIODevice`; `LanDeviceLink` opens a
*separate* TLS socket on an ephemeral port and advertises it in `payloadTransferInfo`. Payload size
`-1` means an endless stream.

**Do not use the payload channel for realtime audio.** Two reasons, both verified in the source:

- `UploadJob::uploadNextPacket()` (core/backends/lan/uploadjob.cpp) stops and closes the input as
  soon as `bytesAvailable() <= 0`. A live capture device that momentarily drains would tear down
  the stream.
- It is TCP. Head-of-line blocking turns one lost Wi-Fi frame into a multi-hundred-ms audio gap.

`audiostream` negotiates its own media socket instead. See `docs/audiostream/PROTOCOL.md`.

Current protocol version is `8` (`core/networkpacket.cpp`). We do not bump it; `audiostream` is
additive and negotiated through the plugin capability lists.

## Realtime audio rules

The media path has a hard deadline. Code in a PipeWire `on_process` callback or any audio callback
must not:

- allocate or free (no `new`, no `QString`, no container growth, no `std::function` that captures)
- take a lock that a non-realtime thread can hold (use a lock-free SPSC ring buffer)
- do I/O, log, or touch D-Bus
- call into Qt object machinery (`QObject`, signals, timers) - hand off with an atomic + `QMetaObject::invokeMethod(..., Qt::QueuedConnection)`

Buffers between the audio callback and the network thread are preallocated at session start and
sized from the negotiated frame duration. If you find yourself wanting a mutex in the callback, the
design is wrong - say so rather than adding one.

## Dependency notes

Everything the media path needs is already available on this machine:
`libpipewire-0.3`, `opus`, `libpulse-simple`, `speexdsp`, `soxr`, and Qt6's `QDtls`.

Prefer PipeWire directly for capture/playback. `KF6::PulseAudioQt` is already a dependency but it
is a *control* API (sinks, volumes) - it cannot move samples.

## Where things are

| Path | What |
|---|---|
| `core/` | Link/device/packet machinery. Change with care; everything depends on it. |
| `core/backends/lan/` | TLS sockets, mDNS discovery, payload transfer. |
| `plugins/` | One directory per feature. `audiostream` lives here. |
| `app/qml/` | Desktop UI. Per-plugin pages are wired in `DevicePage.qml`. |
| `plasmoid/` | Plasma applet. |
| `docs/audiostream/` | Our design: `PROTOCOL.md` (wire format), `PLAN.md` (roadmap). |
| `tests/` | ctest suite. `pluginloadtest` catches broken plugin metadata. |

## Keeping the docs true

`docs/audiostream/` is the persistent memory of this project. A fresh session starts with no context
beyond these files, so a doc that has drifted from the code is worse than no doc - it actively
misleads the next agent. Treat them as part of the deliverable, not as commentary on it.

**Update in the same change, never "later":**

| When you... | Update |
|---|---|
| change anything on the wire - a field, an event, a default, a codec parameter | `PROTOCOL.md`, in the same commit as the code |
| finish a phase, or change what a phase contains | `PLAN.md` - tick the phase, record what actually shipped if it differs from what was planned |
| measure latency, loss, drift, or CPU | `MEASUREMENTS.md` - numbers with the conditions they were taken under, never numbers alone |
| discover a build/run/debug gotcha that cost you time | this file, in the section it belongs to |
| make a design decision that closed off an alternative | `PLAN.md` or `PROTOCOL.md` - record what was rejected and why, so it is not relitigated |

**Rules:**

- If the code and a doc disagree, the doc is a bug. Fix it or say clearly that it is stale - do not
  silently work around it.
- Write down what was **rejected** and why, not only what was chosen. Most re-work in a vibecoded
  project is rediscovering a dead end someone already walked down. The payload-channel decision in
  `PROTOCOL.md` is the model: the reasons are specific and cite the source file.
- Do not let a doc grow into a changelog. Edit statements in place so they describe the present. Git
  history is the changelog.
- Do not record anything the code already states plainly. Docs carry the *why*, the wire contract,
  the measurements, and the traps - nothing that a reader would get faster from the source.
- Doc edits ride with the code change in one commit. A separate "update docs" commit means the two
  were out of sync in between, and someone branched from there.

## Working style here

- Read the neighbouring code before writing. This codebase has strong local idiom; new code should
  be indistinguishable from what is around it.
- Prefer extending existing infrastructure over adding subsystems.
- The plan in `docs/audiostream/PLAN.md` is phased and each phase ends at something runnable. Do not
  skip ahead to a later phase to make an earlier one look done.
- When a phase's exit criteria are met, say so plainly and stop. Do not add benchmarks, refactors,
  or polish the phase did not ask for. The doc updates listed above are part of the phase, not
  extra work on top of it.
- Commit only when the user asks. Never `git push` without being asked, and never to `upstream`.
