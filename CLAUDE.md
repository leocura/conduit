# CLAUDE.md

Operating manual. Read before touching code.

## What this is

**Conduit** - a device-integration app and its Android client. Where it is going is the phone as a
**companion surface** for the desktop, in the line of the Dreamcast VMU, the Wii U GamePad and the
Touch Bar: a second screen that shows and controls what the desktop is doing, eventually for
selected games and apps.

**`audiostream`** - a low-latency bidirectional audio link, as an alternative to SoundWire - is the
current milestone and the first surface of that kind, not the whole of it. The inherited plugins
(share and transfer, clipboard, input, mpris, notifications, the device model) are the substrate the
rest is built on, so finishing and polishing them is in scope. Rank work by whether a companion
surface will stand on it, not by whether it is `audiostream`.

| Path | Is | From |
|---|---|---|
| `desktop/` | Qt6/KF6 C++20 app and daemon | kdeconnect-kde |
| `android/` | Kotlin client | kdeconnect-android |
| `docs/` | [PROTOCOL.md](docs/PROTOCOL.md), [ROADMAP.md](docs/ROADMAP.md), [MEASUREMENTS.md](docs/MEASUREMENTS.md), [PHASE_A.md](docs/PHASE_A.md), [PHASE_B.md](docs/PHASE_B.md) | ours |

One repository, both halves, both histories preserved under their prefixes. **Syncing from either
KDE upstream is given up** - that was the price of ending the drift between two trees, paid
knowingly. `origin` is `github.com/leocura/conduit`, private.

Both histories predate the prefixes, so `git log -- desktop/<path>` stops at the merge. `git blame`
reaches through unaided; for the log, use `git log --full-history -- <path-without-prefix>`. Bare
clones of the two originals are at `~/conduit-backup/`.

**Never push to any KDE remote, never open a merge request on invent.kde.org, never post to KDE
trackers or lists.** `desktop/AGENTS.md` and `desktop/CONTRIBUTING.md` are upstream's files, kept as
they are; they prohibit AI-engineered contributions to KDE. They bind contributions upstream, not
work here, but the consequence is firm. If something here is genuinely upstreamable, the user
rewrites and submits it as a human.

**Conduit cannot see, or be seen by, stock KDE Connect.** Discovery, ports and local names are ours;
the `kdeconnect.` packet prefix and `protocolVersion` 8 are not. The table and the reasons are in
[PROTOCOL.md](docs/PROTOCOL.md#identity) and are not repeated anywhere else.

C++ classes, file names, i18n domains and the Kotlin `namespace` still say `kdeconnect`. That was to
keep upstream merges possible; with sync given up the reason is weaker, but ~1200 symbols and every
translation catalog is still the cost, and the phone shares none of it. Not a task, not a
prohibition - a decision to take deliberately if ever.

## Desktop

```bash
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug -DBUILD_TESTING=ON && cmake --build build -j 4
```

```bash
ctest --test-dir build --output-on-failure -E notificationstest
```

**`-j 4` is not tuning.** Default Ninja parallelism OOMs this machine (12 cores, 15 GB, ~1 GB per
Debug TU) and takes the running daemon and the editor with it. `notificationstest` hangs here - it
wants a notification service a bare session does not have.

Do **not** `sudo make install`. Run in place:

```bash
QT_PLUGIN_PATH=$PWD/desktop/build/bin ./desktop/build/bin/conduitd
```

| Trap | |
|---|---|
| `QT_PLUGIN_PATH` | **mandatory**. Without it the daemon starts fine, loads **zero** plugins, and says nothing. A device that pairs but has no features is this, every time |
| `QT_FORCE_STDERR_LOGGING=1` | without it `qCDebug` goes to the journal and the log looks empty |
| Debug output | `QT_LOGGING_RULES="conduit.plugin.<name>.debug=true"`, default severity is Warning |
| An installed daemon may already hold the name | `pgrep -x conduitd` (**not** `pgrep -f`, which matches the checking command itself), then `--replace` |
| `conduit-cli -l` | lists *remembered* devices; an id from it may address a corpse. Use `-a` |
| `The name is not activatable` | the daemon is not running. Not a D-Bus registration problem |
| Stale binaries | a renamed CMake target does not delete what the old name built. Delete old `build/bin/*` by hand |
| `appstreamtest` | validates `build/install_manifest.txt`, not the source tree. Fix `data/*.metainfo.xml`, reinstall, then re-run |
| `TestDaemon` under `QTEST_GUILESS_MAIN` | brings up every plugin on a loopback link, and `VirtualMonitorPlugin::connected()` dereferences a `QScreen` a guiless test does not have. Segfaults before the first test line, in a backtrace naming neither. If you only need a `Device`, construct `TestDevice` directly |

### Installing (the UI needs it)

The desktop app, plasmoid and settings pages exist but are unreachable from the build tree: the
applet must be a KPackage under a data dir, and the QML module must be on the import path.
**[`desktop/install.sh`](desktop/install.sh)** does the whole sequence, is idempotent, and
`install.sh uninstall` reverses it. Do not hand-roll the cmake invocation; every flag is there
because leaving it out fails without naming itself:

- `KDE_INSTALL_USE_QT_SYS_PATHS=OFF` - ECM turns it on when the prefix matches Qt's and caches it,
  then aims plugins at `/usr/lib/qt6/plugins` and dies on "Maybe need administrative privileges".
- `KDE_INSTALL_AUTOSTARTDIR=~/.config/autostart` - the default lands in `$PREFIX/etc/xdg/autostart`,
  which no session reads, so nothing runs at login and **the phone can never reach the desktop**.
- Plugins go to `~/.local/lib/plugins` and QML to `~/.local/lib/qml`, which Qt searches by default
  for neither. The script writes `~/.config/environment.d/`, and pushes the same values into the
  live session with `systemctl --user set-environment` **and**
  `dbus-update-activation-environment --systemd` - the second is what a D-Bus-activated daemon
  inherits from. Qt6 reads `QML_IMPORT_PATH`; `QML2_IMPORT_PATH` is the Qt5 spelling.
- The session bus caches its service directory, so a fresh service file gets "The name is not
  activatable" until `ReloadConfig`. `plasmashell` caches its environment, so it reports
  `module ... is not installed` until `install.sh --restart-shell` or a logout.

Pairings live in `~/.config/conduit`. Do not delete it "for a clean state" - it throws the pairing
away and the user re-approves on the phone.

### Two daemons on one machine

```bash
dbus-run-session -- env XDG_CONFIG_HOME=/tmp/conduit-a QT_PLUGIN_PATH=$PWD/desktop/build/bin QT_FORCE_STDERR_LOGGING=1 ./desktop/build/bin/conduitd
```

- Only the first binds TCP 8805; the second connects out and one link serves both directions.
- No CLI accepts a pairing: `requestPairing` on one over D-Bus, `acceptPairing` on the other,
  `pairStateAsInt` returns 3. Calling `requestPairing` on an already paired device **kills the
  daemon** here (pairing notification, no notification service). Check the state first.
- **Only one of the two reliably exports its per-device plugin objects**, and which one varies
  between runs. Probe `/modules/conduit/devices/<id>/<plugin>` on each bus and drive whichever
  answers; choose the session direction so the end you can talk to is the end you need.
- Per-device plugin config is `$XDG_CONFIG_HOME/conduit/<device-id>/kdeconnect_<plugin>/config`,
  plain INI, no group header. Write it before starting the daemon to configure from a harness.
- `gdbus call` has no default bus - without `--session` it fails with "No connection endpoint
  specified" even when `DBUS_SESSION_BUS_ADDRESS` is set.
- **Every killed daemon leaves `/tmp/kdeconnect.daemon-XXXXXX`** holding a clipboard image, ~1.5 MB
  each. A phase of testing filled a 7.8 GB tmpfs and every later run failed for unrelated-looking
  reasons. Clean between runs with no daemon running.

### A lossy link without root

`tc` needs `CAP_NET_ADMIN`, and an unprivileged user namespace grants it inside its own netns:

```bash
unshare -Urn -- bash -c 'ip link set lo up; unshare -n sleep 3600 & sleep 0.3; ip link add veth-a type veth peer name veth-b; ip link set veth-b netns $!; ip addr add 10.9.0.1/24 dev veth-a; ip link set veth-a up; nsenter -t $! -n ip addr add 10.9.0.2/24 dev veth-b; nsenter -t $! -n ip link set veth-b up; bash'
```

- The ends must be in **different** namespaces, or both addresses are local, traffic goes via
  loopback and the qdisc is never consulted.
- Put loss on **UDP only**, or the TLS control socket takes it and a 15% run measures TCP:
  `tc qdisc add dev veth-a root handle 1: prio; tc qdisc add dev veth-a parent 1:3 handle 30: netem loss 5%; tc filter add dev veth-a protocol ip parent 1: prio 1 u32 match ip protocol 17 0xff flowid 1:3`
- `ip netns add` fails here (wants to mount under `/var/run/netns`); move a veth end by PID instead.
- Namespaces isolate the network only - PipeWire, D-Bus and the filesystem still work. Start the bus
  with `dbus-daemon --address="unix:path=..."` so the socket path is known in advance. The *system*
  bus rejects clients from inside, so logind/UPower errors there are harmless.

### Audio

PipeWire, no PulseAudio daemon (`pactl` talks to pipewire-pulse). `pw-play`, `pw-record`, `pw-cli`,
`pw-link`, `pw-top` are the fastest way to see what the engine is doing.
`./desktop/build/bin/audiostream-selftest sink --seconds 60`.

- A new sink can become the **default** the moment it appears, sending the user's sound to the phone
  unasked. The node sets `node.dont-fallback`, `node.ignore-default` and a low `priority.session` to
  stop that. Check `pactl get-default-sink` around any change to node properties.
- **`node.virtual` is not one of them and must not be added.** It removes the node from Plasma's
  output list, so the phone cannot be selected at all. Measured with null sinks carrying one
  property each: the first two stay listed, `node.virtual` does not.
- Those properties stop the *automatic* choice only. Selecting our sink once writes
  `default.configured.audio.sink=` into `~/.local/state/wireplumber/default-nodes` and wireplumber
  restores it forever after. Read a moved default as a remembered choice before suspecting the
  properties; `pactl set-default-sink <other>` clears it.
- `pw_stream` nodes belong to the client connection and die with the process, `SIGKILL` included.
  Never load `module-null-sink` instead: it outlives whoever asked for it.
- Port names are `<sink>:playback_FL` and `<sink>:monitor_FL` on a capture engine, `<mic>:capture_FL`
  on a playback engine. Source outputs are **not** `output_FL`.
- For a continuous signal use `ffmpeg -re -f lavfi -i "aevalsrc=..." -f pulse -device <node.name>`;
  escape commas inside `between(t\,a\,b)`. To measure latency, do not loop the link back - see
  MEASUREMENTS.md for the two-channel probe and why the loop does not work.

## Android

| | |
|---|---|
| Toolchain | Gradle 9.5.1 (wrapper), AGP 9.3.1, Kotlin 2.4.10, KSP 2.3.11, JDK 17 from the system |
| SDK | `compileSdk`/`targetSdk` 37, `minSdk` 23 (audiostream declares 26 via `Plugin.minSdk`) |
| SDK root | `~/Android/Sdk`, told to Gradle by gitignored `local.properties`; `ANDROID_HOME` is unset |
| Native | NDK `29.0.14206865`, CMake `3.31.6` (**not** 4.x - it drops `cmake_minimum_required(<3.5)`, which vendored C libraries still declare) |
| libopus | **1.5.2** vendored unmodified at `src/main/cpp/opus`, static, ABIs `arm64-v8a` and `armeabi-v7a` |
| App id | `io.github.leocura.conduit`, `.debug` for debug builds |

```bash
./gradlew assembleDebug && ./gradlew testDebugUnitTest && ./gradlew installDebug
```

- **`platforms;android-37` does not exist** - platforms are minor-versioned (`android-37.0`). A batch
  `--install` containing a bad path prints one line, installs everything else and **exits 0**, then
  the build fails for an unrelated-sounding reason. Ignore `source.properties` claiming
  `Platform.Version=17`; the `AndroidVersion.ApiLevel` beside it is right.
- `sdkmanager --list` prints `/` separators and `--install` takes `;`, so grepping the list for the
  install path matches nothing.
- **MIUI blocks `installDebug`** with `INSTALL_FAILED_USER_RESTRICTED`. Nobody cancelled anything: it
  is the "Install via USB" developer option, enforced in the package manager, so `adb install` and
  push-to-`/data/local/tmp` fail identically. Must be toggled by hand once; it survives reboots. Not
  about the APK, signing or the debug id.
- `OPUS_DRED` and `OPUS_OSCE` are forced off - tens of megabytes of neural weights, and the
  concealment this needs is classic PLC and inband FEC. `ANDROID_STL=none`; nothing here is C++.
- **`assembleRelease` had never been installed on a device before packaging work started** - every
  prior install was `installDebug`, which never minifies. The first real release install crash-
  looped immediately on a Galaxy A22 (SM-A225M/DSN); `isMinifyEnabled false` fixed it, R8 shrinking
  something reflection needs. `proguard-rules.pro`'s two existing `-keep` rules (sshd/mina,
  android-smsmms) are the same failure mode found the hard way twice already. The specific class
  this time is not isolated - minification is off in the `release` buildType until it is.
- Tests are JVM-side (JUnit, MockK, Robolectric, JSONassert). No ktlint/spotless/detekt - match the
  file you are editing.

**Plugin anatomy:** model on `plugins/systemvolume/SystemVolumePlugin.kt`. A `Plugin()` subclass
annotated `@LoadablePlugin`; override `displayName`, `description`, `supportedPacketTypes`,
`outgoingPacketTypes`; handle `onPacketReceived`, use `onCreate`/`onDestroy` for session lifetime.
**Discovery is KSP, not a registry** - there is no list to add yourself to. Strings go in
`res/values/strings.xml`, English only; translations come from KDE's l10n via `po/`.
`src/main/java/org/kde/kdeconnect/plugins/README.txt` is **stale in four ways** and will mislead you;
follow a real plugin.

**Audio traps, all paid for on the device:**

- **Keep the latency in the jitter buffer.** A blocking `AudioTrack` write fills the track's whole
  buffer (~80 ms; `getMinBufferSize` will not go below it) and the jitter buffer then runs at 0 ms
  forever. Everything still plays, which is why it is easy to miss. Cap the effective queue with
  `setBufferSizeInFrames` so the blocking write paces. `Thread.sleep` against `playbackHeadPosition`
  is a trap - it consumes slower than packets arrive and the buffer climbs without bound.
- **Do not estimate drift from buffer depth alone** - it is quantised to whole frames, and a trend
  over a three-valued signal invents slopes at the 200 ppm bound. Sample jitter buffer plus
  `AudioTrack.queuedFrames`, which is in samples and makes the sum continuous. That change took the
  reading from a 44-200 ppm swing to a steady 23 ppm.
- **Stall the estimator, never the resync valve.** An early return that skipped both left a device
  underrunning at 310 ms of buffer against a 20 ms target with `resyncs` still 0. And a resync steps
  the fill, which reads as hundreds of ppm, so call `stalled()` when you resync too.
- Wi-Fi power save with the screen off adds tens of ms of bursty jitter; `WIFI_MODE_FULL_LOW_LATENCY`
  is the knob, and MEASUREMENTS.md records that it was **not sufficient on its own**.

## Testing the two halves against each other

**`desktop/audiostream-dev.sh` first.** `status` says daemon up, devices seen, sink present; then
`start`, `stop`, `restart`, `log [n]`, `watch`, `start-session [to-peer|from-peer]`, `sessions`,
`phone [n]`.

- **Pairing must be accepted from the CLI** when only `conduitd` runs - there is no applet to click
  and the request expires silently. `conduit-cli --pair -d <id>` accepts an incoming request as well
  as making one.
- The debug app pairs as a **new device id** with its own certificate.
- The desktop **caches the device name** from the identity packet, so renaming on the phone changes
  nothing until it re-announces: force-stop the app, relaunch, `conduit-cli -l --refresh`.
- `ufw` must be open on `8805:8853` both protocols or the desktop never hears the phone. Needs sudo
  and cannot be done by an agent.

## Hard rules

Set globally in `desktop/CMakeLists.txt`. Violating them is a compile error with a bad message.

| Flag | Consequence |
|---|---|
| `QT_NO_KEYWORDS` | no `signals:`, `slots:`, `emit`, `foreach`. Use `Q_SIGNALS:`, `Q_SLOTS:`, `Q_EMIT` |
| `QT_NO_CAST_FROM_ASCII` | no implicit `const char*` -> `QString`. `QStringLiteral`, or `QLatin1String`/`QLatin1Char` to compare |
| `QT_NO_URL_CAST_FROM_STRING` | no implicit `QString` -> `QUrl` |
| `QT_NO_CONTEXTLESS_CONNECT` | every `connect()` with a lambda needs a context object as 3rd argument |

- **C++20**, no compiler extensions. **ASCII only** in source and docs: `-`, `...`, `x`, `->`, `"`.
- SPDX header on every new file. `#pragma once` in `plugins/`, include guards in `core/` - match the
  directory. `.cpp` files end with `#include "moc_foo.cpp"`, plus `foo.moc` when the file uses
  `K_PLUGIN_CLASS_WITH_JSON`.
- clang-format is enforced by an ECM-installed pre-commit hook. `.clang-format` is generated and
  gitignored - do not create or edit it.
- Comments are sparse here. Match that, and explain **why**, never what.

**Desktop plugin anatomy** - all of it or it silently will not load: `plugins/foo/CMakeLists.txt`
with `kdeconnect_add_plugin`; `fooplugin.{h,cpp}` subclassing `KdeConnectPlugin` with
`Q_CLASSINFO("D-Bus Interface", "io.github.leocura.conduit.device.foo")`;
`kdeconnect_foo.json` declaring `X-KdeConnect-OutgoingPacketType` and
`X-KdeConnect-SupportedPacketType`; `add_subdirectory(foo)`. **Those two arrays are the capability
handshake** - a type absent from the supported list is dropped before the plugin sees it.
`kdeconnect_add_plugin` generates the logging category header (`plugin_foo_debug.h`,
`KDECONNECT_PLUGIN_FOO`).

## Realtime audio rules

Code in a PipeWire `on_process` or any audio callback must not: allocate or free (no `new`, no
`QString`, no container growth, no capturing `std::function`); take a lock a non-realtime thread can
hold (use the lock-free SPSC ring); do I/O, log, or touch D-Bus; call into Qt object machinery -
hand off with an atomic plus `QMetaObject::invokeMethod(..., Qt::QueuedConnection)`.

Buffers between callback and network thread are preallocated at session start from the negotiated
frame duration. **If you want a mutex in the callback, the design is wrong** - say so rather than
adding one. A callback that blocked is heard as clicks and gets diagnosed as "network problems"
three layers away.

Everything the media path needs is present: `libpipewire-0.3`, `opus`, `speexdsp`, `soxr`, Qt6
`QDtls`. `KF6::PulseAudioQt` is a *control* API and cannot move samples.

## Keeping the docs true

`docs/` is this project's memory; a fresh session starts with nothing else. A drifted doc is worse
than no doc.

| When you | Update, in the same commit |
|---|---|
| change anything on the wire | `docs/PROTOCOL.md` |
| finish or change a milestone | `docs/ROADMAP.md` |
| measure latency, loss, drift, CPU | `docs/MEASUREMENTS.md`, with the conditions |
| lose time to a build/run/debug trap | this file |
| close off an alternative | `docs/ROADMAP.md`, in the decisions table |

- **A doc edit that describes new behaviour rides with the code implementing it.** The transport
  specific silence timeout was changed in PROTOCOL.md alone and the desktop kept the old behaviour
  for a day; that is the failure this rule exists for.
- Record what was **rejected** and why. Most rework is rediscovering a dead end.
- Do not let a doc become a changelog - edit in place so it describes the present. Git is the log.
- Do not restate what the code says plainly. Docs carry the why, the contract, the numbers, the traps.

## Working style

Read the neighbouring code first; this codebase has strong local idiom and new code should be
indistinguishable. Prefer extending existing infrastructure to adding subsystems. Milestones end at
something runnable - do not skip ahead to make an earlier one look done. When exit criteria are met,
say so and stop: no unrequested benchmarks, refactors or polish. Commit only when asked. Never
`git push` without being asked.
