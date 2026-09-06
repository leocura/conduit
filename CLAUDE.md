# CLAUDE.md

Operating manual for agents working in this repo. Read this before touching code.

## What this repo is

**Conduit** - a device-integration app for the desktop, descended from
[kdeconnect-kde](https://invent.kde.org/network/kdeconnect-kde) (Qt6/KF6, C++20). Its reason to
exist is **`audiostream`**, a low-latency bidirectional audio link between the desktop and a paired
device, as an alternative to SoundWire; everything else is inherited working machinery.

- `origin` -> `https://github.com/leocura/speed.git` (private, standalone - not a GitHub fork)
- `upstream` -> `https://invent.kde.org/network/kdeconnect-kde.git` (read-only, for syncing)
- work branch -> `speed/audio-stream`

**The other half of the feature sits next to this one.** Both trees live under `~/conduit/`, as
`desktop/` (this one) and `android/` - the client, branch `audiostream`, forked from
kdeconnect-android with **no `origin`** and an `upstream` as off limits as ours. It plays desktop
audio today. They are two repositories under one directory and not one repository, because each
syncs from a different KDE project; `~/conduit/README.md` is the map of which document owns what.

That tree's `CLAUDE.md` is authoritative about it, and is worth reading before any change to the
wire or to session lifetime, because that is where such a change is felt first - the
transport-specific silence timeout and the sink's visibility both came back from it. **This repo
owns the scope of both halves**, in `docs/audiostream/PLAN.md`: the desktop's phases, the phone's
milestones, and what the desktop still owes the phone.

### Conduit is a separate app, not a KDE Connect remix

It has its own identity and **cannot see, or be seen by, a stock KDE Connect device**. What that
means concretely:

| Surface | Conduit | Was |
|---|---|---|
| Discovery | `_conduit._udp` | `_kdeconnect._udp` |
| Ports | 8805-8853 (media 8828-8853) | 1716-1764 (media 1739-1764) |
| D-Bus name | `io.github.leocura.conduit` | `org.kde.kdeconnect` |
| Object paths | `/modules/conduit/...` | `/modules/kdeconnect/...` |
| Config | `~/.config/conduit` | `~/.config/kdeconnect` |
| Plugin namespace | `conduit` (`findPlugins("conduit")`) | `kdeconnect` |
| Logging | `conduit.plugin.<name>` | `kdeconnect.plugin.<name>` |
| Notifyrc component | `conduit` | `kdeconnect` |
| PipeWire nodes | `conduit_<id>_{sink,mic}` | `kdeconnect_<id>_...` |

Two things were deliberately **not** renamed, and both will look like oversights if you do not know
why:

- **Wire packet types keep the `kdeconnect.` prefix** (`kdeconnect.battery`, `kdeconnect.audiostream`).
  They are the dialect the Android client inherits from kdeconnect-android. Renaming them breaks
  every inherited plugin unless the phone changes in lockstep, and no user can see the difference.
- **C++ classes, source file names and translation domains keep their `kdeconnect`/`KdeConnect`
  names** (`KdeConnectPlugin`, `kdeconnect_foo.json`, `i18nd("kdeconnect-app", ...)`). `upstream` is
  still a live remote for syncing, and renaming ~1200 symbols would make every future merge
  unresolvable. The i18n domains additionally carry all the existing translations - rename one and
  that catalog silently falls back to English.

The rule: **rename what the world sees, keep what upstream and the phone share.**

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
QT_PLUGIN_PATH=$PWD/build/bin ./build/bin/conduitd
```

**`QT_PLUGIN_PATH` is mandatory, not an optimisation.** Nothing installs Conduit's plugins into a
path Qt searches by default. Without the variable the daemon starts fine and loads **zero** plugins,
with no error that says so. If a device pairs but has no features, this is why.

`PluginLoader` uses `KPluginMetaData::findPlugins("conduit")`, which appends the `conduit` namespace
to each Qt library path - so the built plugins at `build/bin/conduit/*.so` are found via
`build/bin`. ECM sets exactly this variable for the ctest suite, so it is the project's own
convention, not our invention.

No *system* daemon competes for the D-Bus name (`/etc/xdg/autostart` and
`/usr/share/dbus-1/services` entries went with the package). An installed one does - see below - so
check `pgrep -x conduitd` before starting a build-tree daemon, and pass `--replace` to take over
from whichever is up.

### The GUI needs an install, and `~/.local` is the one that needs no root

The desktop app, the Plasma applet and the per-plugin settings page all exist and are wired
(Phase 5), but none of them is reachable from the build tree: the applet has to be a KPackage under
a data dir before Plasma will list it, and `io.github.leocura.conduit` has to be on the QML import path
before either UI can import it. Driving the plugin over `gdbus` instead is what `audiostream-dev.sh`
is for, and it is a workaround for the missing install, not for a missing UI.

`sudo make install` is still banned. **[`install.sh`](install.sh) is the supported way** - it does
the whole sequence, is idempotent, and `install.sh uninstall` reverses it:

```bash
./install.sh
```

```bash
./install.sh status
```

Do not hand-roll the cmake invocation. Every flag in the script is there because leaving it out
fails in a way that does not name itself:

- **`KDE_INSTALL_USE_QT_SYS_PATHS=OFF`.** ECM turns it *on* whenever the install prefix matches Qt's
  own, which it does on the first `/usr` configure, and then caches it. Change only the prefix and
  the install still aims plugins at `/usr/lib/qt6/plugins/conduit` and dies on `Maybe need
  administrative privileges`, which reads like the prefix did not take.
- **`KDE_INSTALL_AUTOSTARTDIR=~/.config/autostart`.** The default puts the entry in
  `$PREFIX/etc/xdg/autostart`, which no session reads. D-Bus activation only fires when a local UI
  asks for the daemon, so without this nothing runs at login and **the phone can never reach the
  desktop** - the one failure that looks like a networking problem and is not.
- Plugins land in `~/.local/lib/plugins`, **not** `lib/qt6/plugins`, and QML in `~/.local/lib/qml`.
  Qt searches neither, so both need an environment variable, and `QT_PLUGIN_PATH` fails in the
  silent way described above. The script writes
  `~/.config/environment.d/50-conduit-local.conf`, which only applies at login, and then pushes the
  same values into the live session with `systemctl --user set-environment` *and*
  `dbus-update-activation-environment --systemd`. The second is what a D-Bus-activated daemon
  inherits from; without it activation succeeds and loads zero plugins.
- Qt6 reads `QML_IMPORT_PATH`. `QML2_IMPORT_PATH` is the Qt5 spelling and is not what to reach for.
- **The session bus caches its service directory.** A freshly installed
  `~/.local/share/dbus-1/services/io.github.leocura.conduit.service` gets `The name is not activatable` -
  the same message you get when there is no service file at all, so it looks like the install
  failed. The script calls `org.freedesktop.DBus.ReloadConfig` for this.
- **`plasmashell` caches the environment it started with.** It keeps loading the applet without
  `QML_IMPORT_PATH` and reports `module "io.github.leocura.conduit" is not installed` however many
  times you reinstall. `install.sh --restart-shell`, or log out.

Building with the default Ninja parallelism **OOMs this machine** - 12 cores against 15 GB, and a
Debug TU here costs about a gigabyte. It took the running daemon and the editor with it. Use
`cmake --build build -j 4`.

Renaming a CMake target does not delete the binary the old name built. `build/bin` kept a full set
of stale `kdeconnect*` executables and a stale `build/bin/kdeconnect/` plugin directory next to the
new ones, all of them runnable and all of them wrong. Delete them by hand after a target rename.

**`appstreamtest` validates the files in `build/install_manifest.txt`, not the source tree.** Fix
`data/*.metainfo.xml` and it still fails, quoting the old content, because it is reading the copy in
`~/.local/share/metainfo` from the last `cmake --install`. Reinstall, then re-run. Its `--no-net`
means `url-not-reachable` never fires there, so a homepage pointing at a private repo is fine in the
test and a warning when you run `appstreamcli validate` by hand.

Pairings live in `~/.config/conduit`, which is **not** the `~/.config/kdeconnect` any previous KDE
Connect used - the rename orphaned every pairing made before it, and the phone has to approve
Conduit as a new device. That is correct, not a bug: the device identity and its pinned certificate
belong to the app, and a Conduit peer is a different app on a different port. Do not delete this
directory to "get a clean state" either - it throws the pairing away and the user re-approves on the
phone again.

Useful CLI:

```bash
./build/bin/conduit-cli --list-devices --id-only
```

### Two daemons on one machine

The `audiostream` phase exit criteria need a second peer. Two build-tree daemons work, each with
its own D-Bus session and its own config directory:

```bash
dbus-run-session -- env XDG_CONFIG_HOME=/tmp/conduit-a QT_PLUGIN_PATH=$PWD/build/bin QT_FORCE_STDERR_LOGGING=1 QT_LOGGING_RULES="conduit.plugin.audiostream.debug=true" ./build/bin/conduitd
```

Print `DBUS_SESSION_BUS_ADDRESS` from inside each session and set it to aim `conduit-cli` or
`gdbus` at one daemon or the other.

- `QT_FORCE_STDERR_LOGGING=1` is not optional: without it Qt routes every `qCDebug` to the journal
  and the daemon's own log looks completely empty.
- Only the first daemon binds TCP 8805. The second discovers it and connects out; one link serves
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
  `/modules/conduit/devices/<id>/<plugin>` is often missing on one of them, and which one varies
  between runs. `conduit-cli --list-available` agrees, reporting zero devices on the same side.
  Do not wait for both; probe the object path on each bus, drive whichever answers, and choose the
  session direction so that the daemon you can talk to is the end you need to measure.
- `conduit-cli --list-devices` lists devices the config merely remembers. Those have no plugins
  and therefore no D-Bus objects, so the first id it prints is not necessarily one you can call.
- Per-device plugin settings live in
  `$XDG_CONFIG_HOME/conduit/<device-id>/kdeconnect_<plugin>/config`, plain INI with the keys at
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
- **`node.virtual` is not one of them and must not be added.** It reads like it belongs with the
  three above and does something else entirely: it removes the node from Plasma's output list, so
  the phone cannot be selected as an output at all and audio has to be moved onto it with `pactl`.
  Measured with null sinks carrying one property each - a node with `dont-fallback` or
  `ignore-default` is still listed, one with `node.virtual` is not.
- Those three properties stop the *automatic* choice only, and an explicit one outranks them.
  Selecting our sink once in the sound settings writes
  `default.configured.audio.sink=conduit_<device>_sink` into
  `~/.local/state/wireplumber/default-nodes`, and wireplumber then restores it every time a session
  recreates the node - so the desktop's audio moves to the phone on session start, forever, with
  the guards working exactly as designed. Read a moved default as a remembered choice in that file
  before concluding the node properties regressed; `pactl set-default-sink <other>` clears it.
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
   `Q_CLASSINFO("D-Bus Interface", "io.github.leocura.conduit.device.foo")`, override `receivePacket()`,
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
  QT_LOGGING_RULES="conduit.plugin.foo.debug=true" ./build/bin/conduitd --replace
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
