# CLAUDE.md

Operating manual for agents working in this repo. Read this before touching code.

Everything here was read out of this tree at `23b3b845`, out of the desktop implementation at
`/home/leocura/conduit/desktop`, or measured on this machine. The build has been run - see "Build, run,
test" for what it needs and what it costs.

## What this repo is

The **Android client of Conduit**, built as a personal fork of
[kdeconnect-android](https://invent.kde.org/network/kdeconnect-android) and carrying an
**`audiostream`** client so the desktop can play audio on this phone. It is the other half of the
feature built in `/home/leocura/conduit/desktop` (branch `speed/audio-stream`), which has ticked all
seven of its phases and is the peer this client talks to. **Both trees now live side by side under
`~/conduit/`** - `desktop/` and `android/`, two separate repositories with two different KDE
`upstream`s, which is why they are not one repository and will not become one. `~/conduit/README.md`
says which document owns what. That desktop stopped being a kdeconnect-kde fork in
its `9eace9576` and became **Conduit**, its own app; this tree followed.

Desktop -> phone is the primary direction and the whole point. Phone -> desktop is second and is
not in scope until the receive path holds for hours.

- `upstream` -> `https://invent.kde.org/network/kdeconnect-android.git` (read-only, for syncing)
- `origin` -> **not set**. The clone's remote was renamed to `upstream` on purpose, so that a
  reflexive `git push` fails instead of succeeding at the worst possible target. Add an `origin`
  only when the user has agreed to a private repository.

### Conduit cannot see stock KDE Connect, and four constants here are why

The desktop's rename moved discovery and the port range, so a stock `kdeconnect-android` build and
a Conduit desktop never meet - and there is no error on either side saying so, they simply do not
find each other. These carry the new identity:

| What | Now | Was | Where |
|---|---|---|---|
| mDNS service type | `_conduit._udp` | `_kdeconnect._udp` | `MdnsDiscovery.SERVICE_TYPE` |
| UDP identity + TCP link | `8805` | `1716` | `LanLinkProvider.UDP_PORT`, `MIN_PORT` |
| Top of the TCP range | `8853` | `1764` | `LanLinkProvider.MAX_PORT` |
| Payload transfer and sftp | `8828-8853` | `1739-1764` | `LanLinkProvider.PAYLOAD_TRANSFER_MIN_PORT`, `SimpleSftpServer.PORT_RANGE` |

`audiostream` media ports are **8828-8853** as well, per PROTOCOL.md. Nothing here binds one yet -
this client only answers offers and dials out - so that range first matters at milestone 6.

The app itself is Conduit too: `applicationId` `io.github.leocura.conduit`, label "Conduit" ("Debug
Conduit" for the debug build), and the name is **no longer translated** - the localized
`kde_connect` strings were deleted so every locale reads Conduit, which is what the desktop did to
its 56 localized `Name=` lines. The About screen's bug link points at
`github.com/leocura/speed/issues`; its source-code and donate links are gone, because this tree is
published nowhere and the donation would have gone to KDE for something they did not ship.

Deliberately **not** renamed, each of which reads as an oversight without this note:

- **Wire packet types keep the `kdeconnect.` prefix** - `kdeconnect.audiostream`,
  `kdeconnect.battery`, all of them - and `protocolVersion` stays 8. Both trees speak that dialect,
  renaming it means changing every inherited plugin on both sides at once, and no user can see it.
  Conduit is a different network identity, not a new protocol.
- **Packages, class names, `po/` and the Gradle `namespace`** (`org.kde.kdeconnect_tp`, which `R`
  and `BuildConfig` are generated into) stay upstream's, for the reason the desktop kept its C++
  symbols: `upstream` is a live remote and renaming them makes every future merge unresolvable.
- **The certificate subject keeps `O=KDE, OU=KDE Connect`** in `SslHelper`, because the desktop
  kept its own and the fingerprint is taken over the whole certificate.
- Internal storage keys - the run-command widget's prefs file, the MPRIS session tag - keep their
  old names. Nothing outside the app reads them.

The rule, borrowed from the desktop: **rename what the world sees, keep what upstream and the peer
share.**

Two consequences. This installs **beside** the old build as a different app, with a new data
directory, a new certificate and a new device id. And the desktop's config moved to
`~/.config/conduit`, so every pairing made before the rename is dead on both sides - the phone
approves Conduit once, from scratch.

### Do not submit anything from this fork upstream

Unlike kdeconnect-kde, this tree carries no `AGENTS.md` or `CONTRIBUTING.md`, so do not go looking
for the rule here and conclude it does not apply. `/home/leocura/conduit/desktop/AGENTS.md` is where it is
written: KDE Connect does not accept merge requests that are fully or predominantly AI-engineered,
an agent must not run `git push` or create an MR on the user's behalf, and it warns that automated
MR submission can get a contributor **banned from the project**. That file is kdeconnect-kde's and
binds contributions there; extending it to this repo is our own decision, made because it is the
same team, the same policy, and the same ban. The consequence is firm:

**Never run `git push` to `upstream`, never open a merge request on invent.kde.org, never post to
KDE bug trackers or mailing lists.** Pushing to a private `origin` is fine when the user asks. If
something here turns out to be genuinely upstreamable, the user rewrites and submits it as a human,
on their own.

`README.md` points bug reports at KDE's Bugzilla and patches at KDE's GitLab. That is upstream's
instruction to upstream's contributors. It is not ours.

## The spec is not in this repo

The wire contract and the design reasoning live with the desktop implementation. Read these before
writing anything; they were written for this client specifically and answer most questions that
would otherwise be guesses:

| Path | What |
|---|---|
| `/home/leocura/conduit/desktop/docs/audiostream/PROTOCOL.md` | The wire contract. Authoritative. |
| `/home/leocura/conduit/desktop/docs/audiostream/ANDROID_GUIDELINES.md` | What this client needs: desktop behaviour, platform constraints, the traps already paid for, and what this device has since overturned. |
| `/home/leocura/conduit/desktop/docs/audiostream/PLAN.md` | **The scope and status of both halves**, this client's milestones included. How the desktop got here and what each phase rejected. |
| `/home/leocura/conduit/desktop/docs/audiostream/MEASUREMENTS.md` | Every number either half has measured, with the conditions they were taken under. |
| `/home/leocura/conduit/desktop/plugins/audiostream/` | The reference implementation. When a doc and it disagree, the code wins and the doc is a bug. |

**If you change the wire format, you are changing PROTOCOL.md in the other repo, in the same
change.** Do not fork the spec into this repo. Two copies drift, and the desktop is the side that
already has four hours of soak behind its behaviour.

## Build, run, test

The tree pins its own toolchain:

| Thing | Version |
|---|---|
| Gradle | 9.5.1, via the wrapper |
| Android Gradle Plugin | 9.3.1 |
| Kotlin | 2.4.10, KSP 2.3.11 |
| `compileSdk` / `targetSdk` | 37 |
| `minSdk` | **23** |
| Java source/target, `jvmTarget` | 11 |
| `applicationId` | `io.github.leocura.conduit`, debug builds get `.debug` |
| Gradle `namespace` | `org.kde.kdeconnect_tp`, deliberately still upstream's |

**JDK 17** at `/usr/bin/java` is the only part of the toolchain that comes from the system. There is
still no NDK, no system `gradle` and no Android Studio, and there is **no passwordless sudo**, so
the SDK is user-local:

| Thing | Where |
|---|---|
| SDK root | `/home/leocura/Android/Sdk`, 658 MB installed |
| Told to Gradle by | `local.properties` (`sdk.dir=`), which is gitignored. `ANDROID_HOME` is still unset in the shell |
| `adb` | `/home/leocura/Android/Sdk/platform-tools/adb`, 37.0.1 |

Exactly four packages are needed and nothing else:

```bash
/home/leocura/Android/Sdk/cmdline-tools/latest/bin/sdkmanager --install "platform-tools" "build-tools;37.0.0" "platforms;android-37.0"
```

cmdline-tools itself is not installable by sdkmanager before sdkmanager exists: take
`commandlinetools-linux-16111833_latest.zip` from `dl.google.com/android/repository` and unzip its
inner `cmdline-tools/` directory to `$ANDROID_HOME/cmdline-tools/latest`. The build numbers are
listed in `repository2-3.xml` at the same host.

**`platforms;android-37` does not exist, and asking for it fails quietly.** Platforms are
minor-versioned now - `android-37.0`, `android-37.1`, `android-37.2`. A batch `--install` that
includes a bad path prints one line, `Package platforms/android-37 not found.`, installs everything
else, and **exits 0**, so it looks like it worked and the build then fails for an unrelated-sounding
reason. `compileSdk = 37` is satisfied by `platforms;android-37.0`. Do not be alarmed by that
package's `source.properties` claiming `Platform.Version=17`; it is wrong in the package and
`AndroidVersion.ApiLevel=37.0` next to it is right.

Two more things about the current tooling that waste time if you expect the old behaviour:

- **`sdkmanager` is deprecated** as of cmdline-tools 23.0.0 and forwards to a new `android` CLI,
  printing three lines about it on every invocation. It still works. `sdkmanager --licenses` is now
  a no-op that says so - there is no license prompt left to script around.
- **`--list` prints `/` separators and `--install` takes `;` separators.** `sdkmanager --list | grep
  'platforms;android-37'` matches nothing even when the package is right there as
  `platforms/android-37.0`.

All three commands pass, run in this order on 2026-09-05:

```bash
./gradlew assembleDebug
```

```bash
./gradlew testDebugUnitTest
```

```bash
./gradlew installDebug
```

`assembleDebug` took **5m22s** cold, which is mostly the wrapper fetching Gradle 9.5.1 and
populating a 2 GB `~/.gradle`; an incremental rebuild after adding one plugin file is ~10s.
`testDebugUnitTest` is 26s and runs **109 tests, 0 failures**. The APK lands at
`build/outputs/apk/debug/conduit-android-debug.apk`, 26 MB. There were **no missing SDK
components once the four packages above were in place** - AGP asked for nothing further, and the
"SDK location not found" failure never appeared because the SDK went in first.

The build is noisy with deprecation warnings from the existing sources (`onActivityResult`,
`PreferenceManager`, `onBackPressed`). They are upstream's and not a signal.

### installDebug and the MIUI restriction

The phone is a **POCO X6 5G** (`garnet`, model `23122PCD1G`) running **Android 13, API 33**, MIUI
`V140`. On MIUI, `installDebug` fails out of the box with:

```
INSTALL_FAILED_USER_RESTRICTED: Install canceled by user
```

Nobody cancelled anything. It is MIUI's **"Install via USB"** developer option, and it is enforced
in the package manager, so `adb install` and `adb shell pm install` fail identically - the usual
"push it to /data/local/tmp and install from the shell" workaround does **not** get around it. The
toggle (with "USB debugging (Security settings)" next to it) is Mi-account gated and cannot be set
from adb; `settings put global adb_install_need_confirm 0` is not the lever either, that key is
`null` on this device and unrelated. It has to be switched on by hand, once, in Developer options.
It survives reboots.

Do not confuse this with anything about the APK, the signing config or the debug `applicationId`.
The same APK installs the moment the toggle is on.

### Native build

This tree had no native code at all until audiostream. It now does, and it is the only native code
here:

| Thing | Value |
|---|---|
| NDK | `29.0.14206865`, pinned as `ndkVersion` in `build.gradle.kts` |
| CMake | `3.31.6`, pinned as `externalNativeBuild.cmake.version` |
| libopus | **1.5.2**, vendored unmodified at `src/main/cpp/opus`, 24 MB, sha256 of the release tarball `65c1d2f78b9f2fb20082c38cbe47c951ad5839345876e46941612ee87f9a7ce1` |
| ABIs | `arm64-v8a` and `armeabi-v7a` only, via `ndk.abiFilters` |

```bash
/home/leocura/Android/Sdk/cmdline-tools/latest/bin/sdkmanager --install "ndk;29.0.14206865" "cmake;3.31.6"
```

**CMake 4.x is available and was deliberately not taken.** It drops
`cmake_minimum_required(VERSION <3.5)` support, and vendored C libraries are exactly the things that
still declare old minimums. 3.31.6 is the last of the 3.x line and has none of that risk.

libopus is vendored rather than fetched at build time so the build works offline and does not
silently change under a new upstream release. It is built static and linked into one
`libkdeconnect_audiostream.so`; the linker drops everything the decoder does not reach, so the
result is 268 KB on arm64 rather than the whole library. `OPUS_DRED` and `OPUS_OSCE` are forced off
- they are tens of megabytes of neural network weights, and the packet loss concealment this client
needs is classic PLC and inband FEC, which are core Opus and need neither.

Cost, measured: the first build carrying native code - CMake configure plus a full compile of
libopus for **both** ABIs - was **16 s** wall clock in total, against about 10 s for the same
incremental build before. Compiling libopus is far cheaper than its reputation suggests. Builds that
do not touch C skip it entirely. The APK went from 24.9 MB to 25.4 MB.

`ANDROID_STL=none` is set because nothing here is C++.

Tests are JVM-side: JUnit, MockK, Robolectric and JSONassert, under `src/test/java`. Lint is AGP's
own with `abortOnError = false` and release checks off. There is **no** `.editorconfig`, ktlint,
spotless or detekt - formatting is by convention, so match the file you are editing.

## Testing against the desktop

**Use `/home/leocura/conduit/desktop/audiostream-dev.sh`.** It wraps everything below and bakes in the two
environment variables that break the daemon silently if you forget them.

```bash
/home/leocura/conduit/desktop/audiostream-dev.sh status
```

That is the first thing to run when it "stopped working": daemon up or not, devices seen, audio sink
present. Then `start`, `stop`, `restart`, `log [n]`, `watch`, `start-session [to-peer|from-peer]`,
`sessions`, `phone [n]`. The log lives at `/home/leocura/conduit/desktop/build/conduitd.log`.

Two traps it exists to avoid, both of which have cost time:

- **`pgrep -f conduitd` matches the checking command's own command line**, so a shell one-liner
  that looks for the daemon that way always reports it running, including when it is dead. Use
  `pgrep -x conduitd`.
- **`conduit-cli -l` lists remembered devices, not reachable ones**, so an id taken from it may
  address a corpse, and D-Bus then answers `No such object path`. Use `-a`.

`error: The name is not activatable` from `conduit-cli` means the daemon is not running at all.
It reads like a permissions or D-Bus registration problem and is not one.

The daemon is the peer. What the script runs, if you need it by hand:

```bash
QT_PLUGIN_PATH=/home/leocura/conduit/desktop/build/bin /home/leocura/conduit/desktop/build/bin/conduitd
```

**`QT_PLUGIN_PATH` is mandatory, not an optimisation.** Without it the daemon starts fine, loads
**zero** plugins, and says nothing about it. A phone that pairs but sees no features is this, every
time.

Watch what the plugin is doing:

```bash
QT_FORCE_STDERR_LOGGING=1 QT_LOGGING_RULES="conduit.plugin.audiostream.debug=true" QT_PLUGIN_PATH=/home/leocura/conduit/desktop/build/bin /home/leocura/conduit/desktop/build/bin/conduitd
```

`QT_FORCE_STDERR_LOGGING=1` is not optional either: without it Qt routes `qCDebug` to the journal
and the daemon's log looks empty.

**There is no system KDE Connect on this machine** - the package is not installed. Conduit's config
is `~/.config/conduit`, created by the rename, so the desktop has a **new device id and
certificate** and nothing in its `trusted_devices` predates it. The old `~/.config/kdeconnect` and
its dead "POCO X6 5G" pairing are read by nothing now. Note the desktop can also be **installed**
(`/home/leocura/conduit/desktop/install.sh`), so a daemon may already be running that is not the one you
started - check `pgrep -x conduitd`, and pass `--replace` to take the name from it.

**Pairing has to be accepted from the CLI, not a dialog.** With only `conduitd` running there is
no Plasma applet to click, and the request expires silently. Request from the phone, then:

```bash
QT_PLUGIN_PATH=/home/leocura/conduit/desktop/build/bin /home/leocura/conduit/desktop/build/bin/conduit-cli --pair -d <device id>
```

`--pair` accepts an incoming request as well as making one. The debug app pairs as a **new device
id** with a new certificate; it does not inherit the release app's.

**The debug app is named "POCO debug"** (Conduit settings -> device name), so it is
distinguishable from the dead "POCO X6 5G" entry in the desktop's list. Renaming does not take
effect on the desktop until the phone re-announces - the desktop caches the name from the identity
packet. `adb shell am force-stop io.github.leocura.conduit.debug` and relaunch, then
`conduit-cli -l --refresh`. Editing the name and wondering why the desktop disagrees is a minute
wasted every time.

### The firewall does not know about Conduit's ports at all

`ufw` is **active** on this machine and `/etc/ufw/user.rules` (world-readable, so you can check
without sudo) allows **1714:1764, both protocols, and nothing in 8805:8853**. Those rules were for
KDE Connect and are now dead weight: the port move left the whole of Conduit outside the firewall.
There is no Conduit profile in `/etc/ufw/applications.d/` either.

This has to be fixed once, with sudo, by hand - there is no passwordless sudo here, so an agent
cannot do it and must ask:

```bash
sudo ufw allow 8805:8853/udp
```

```bash
sudo ufw allow 8805:8853/tcp
```

The UDP rule is the new one and it matters more than the old TCP rule did. The phone's identity
broadcast lands on the desktop's UDP 8805, and without it the desktop only ever learns of the phone
if it happens to hear the mDNS announcement - which is inbound UDP 5353 and is not allowed either.

The TCP rule is the one already paid for once, under the old range. **The desktop always dials out
to the phone** for the control link, and conntrack carries the replies, so inbound TCP is not needed
until the answerer reaches back to the offerer's media port - the first connection that goes
phone -> desktop. Without the rule it fails as a **connect timeout, not a refusal**: the desktop is
demonstrably listening for the whole offer window, so a timeout means a DROP and not a missing
listener. The plugin turns that into `no-transport`, which is correct and says nothing about the
cause. The same missing rule silently breaks desktop -> phone file transfers, because the receiver
connects to the sender.

PROTOCOL.md says the media range sits inside a range "the Conduit ufw rule already opens" so that
"nothing new has to be opened in a firewall for audio to work". **There is no such rule on this
machine**, for either range. Do not go looking for a bug in the client when the symptom is
`no-transport` with a timeout behind it.

### The desktop sink and KDE's output device list

The sink used not to appear under "Output devices" in Plasma's audio applet at all. The cause was
`PW_KEY_NODE_VIRTUAL` on the node in `plugins/audiostream/engine/pipewireengine.cpp`; it is now not
set, and the device shows up.

Established by measurement rather than reading, because guessing here is expensive: create null
sinks carrying one suspect property each and look at which survive in the applet.

```bash
pactl load-module module-null-sink sink_name=probe sink_properties='device.description=Probe node.virtual=true'
```

A plain null sink appears. One with `node.virtual=true` does not. Ones with `node.dont-fallback` or
`node.ignore-default` **do** appear - so those two, which are deliberate and commented and stop the
session manager making the phone the default output the moment a session starts, cost nothing and
must stay. Being invisible and not being the default were separate properties all along, and only
the second was ever intended.

Note that the sink has no `device.id` and is a `pw_stream` rather than a registered device node.
That turned out not to matter for visibility. Do not go rewriting the node as a device on that
theory without measuring first.

You can always route to it explicitly regardless of the applet:

```bash
pactl move-sink-input <stream id> conduit_<device id>_sink
```

**The device still only exists while a session is running**, which is the remaining reason it does
not behave like a real headphone: you cannot select it before there is a session, and it disappears
from the list when the session ends. Making it behave properly means creating the node when the peer
advertises capabilities and starting the session when something routes audio to it. That is desktop
work and has not been done.

Watch the phone side with `adb logcat -d | grep AudioStreamPlugin`. Quote or escape the filter if
you use `logcat -s`: in fish and zsh, `-s AudioStreamPlugin:*` is a glob and fails before adb sees
it.

Start a session from the desktop side over D-Bus, or from its device page in the Conduit app:

```bash
gdbus call --session --dest io.github.leocura.conduit --object-path /modules/conduit/devices/<device id>/audiostream --method io.github.leocura.conduit.device.audiostream.start to-peer
```

`gdbus` has no default bus; without `--session` it fails with "No connection endpoint specified",
which reads like a bad address and is not.

**`/home/leocura/conduit/desktop/plugins/audiostream/interop/thirdparty-peer.py` cannot be your test peer.**
It only ever answers offers and takes the TLS client role, so it is a device exactly like this
client is. Two answerers have nothing to say to each other. It is still worth reading: it is a
second implementation of the same spec, written from the document, and it is the shortest complete
example of the control plane there is.

## Anatomy of a plugin here

Model on `plugins/systemvolume/SystemVolumePlugin.kt`; it is the closest existing analogue.

1. `src/main/java/org/kde/kdeconnect/plugins/audiostream/AudioStreamPlugin.kt`, a
   `class AudioStreamPlugin : Plugin()` annotated **`@LoadablePlugin`** (imported from
   `org.kde.kdeconnect.plugins.PluginFactory.LoadablePlugin`).
2. Override the four abstract members: `displayName`, `description`, `supportedPacketTypes`,
   `outgoingPacketTypes`. Handle traffic in `onPacketReceived(np: NetworkPacket): Boolean`, and take
   `onCreate()` / `onDestroy()` for session lifetime.
3. Packet type constants are `private const val` in the plugin's own `companion object`, named
   `PACKET_TYPE_AUDIOSTREAM` and `PACKET_TYPE_AUDIOSTREAM_REQUEST`.
4. `displayName` and `description` read `R.string.pref_plugin_audiostream` and
   `pref_plugin_audiostream_desc` from `res/values/strings.xml`. Add only the English strings -
   translations come from KDE's l10n pipeline via `po/`.
5. `Plugin` also offers `open val minSdk`, `isCompatible`, `requiredPermissions`, `hasSettings()`
   and `getSettingsFragment()`. Two plugins already override `minSdk`; see
   `remotekeyboard/RemoteKeyboardPlugin.kt`.

**Discovery is KSP, not a registry.** `PluginFactory.initPluginInfo` enumerates
`com.albertvaka.classindexksp.LoadablePlugin`, generated at build time from the annotation. There is
no list to add yourself to. `pluginKey` is just `javaClass.simpleName`, and per-plugin preferences
are stored under `<deviceId>_<pluginKey>_preferences`.

**`src/main/java/org/kde/kdeconnect/plugins/README.txt` is stale and will mislead you.** It predates
the current mechanism and is wrong in four separate ways: it tells you to edit `PluginFactory.java`
and call `registerPlugin` (discovery is now the KSP annotation above), it refers to `.java` plugin
files (they are Kotlin), it says packet type constants go in `NetworkPacket` (that now holds only
`kdeconnect.identity` and `kdeconnect.pair`; per-plugin constants live in the plugin), and it
describes the desktop side in terms of `.desktop` files (the desktop uses JSON metadata now). Follow
an actual plugin, not that file.

## What the desktop enforces

Read out of `/home/leocura/conduit/desktop/plugins/audiostream/audiostreamplugin.cpp`. Satisfy these or get
refused with a reason that is coarse by design and will not tell you which field was wrong.

- **Both packet types go in both arrays**: `kdeconnect.audiostream` and
  `kdeconnect.audiostream.request`, each in `supportedPacketTypes` *and* `outgoingPacketTypes`. A
  type missing from the supported list means packets are dropped before the plugin sees them,
  silently, with no log line on either side. When the peer does not react at all, check this first,
  before anything else.
- **The peer is considered capable** when `protocol > 0` and `codecs` and `directions` are both
  non-empty. `transports` is not part of that check, but no session can start without a common
  entry, so an empty list means the feature never starts and never says why.
- **`sampleRates` must contain 48000.** Nothing else is offered or accepted. It is not a
  negotiation.
- **Echo `capabilities` exactly once per connection**, on receipt. The unsolicited one can arrive
  before the other side has registered a plugin for the type, and an unclaimed packet is dropped
  with no error and no retry. Echoing heals it; echoing more than once loops forever.
- **`certFingerprint` is generated strictly, compared leniently.** Generate as `sha256:` plus
  uppercase colon-separated hex of the SHA-256 over the certificate. The desktop compares with case
  folded, the prefix stripped and all colons removed. Send the digest of this device's certificate,
  check theirs against the one pinned at pairing, and treat a mismatch as `denied` - never a prompt.
- **`direction` is from the offerer's point of view**, and an unrecognised value is refused
  outright, not defaulted.
- **`frameMs` is a closed set** - 5, 10, 20, 40, 60 - and is checked before it sizes anything,
  because it is a sample count in disguise. Channels are 1 or 2. `latencyProfile` and `maxBitrate`
  are clamped rather than refused.
- **Transport comes from the advertised list**, preference `dtls-udp` then `tls-tcp`. Advertising
  only `tls-tcp` gets a TCP offer directly, with no refusal and no re-offer.
- **`port: 0` means the offerer has no media socket.** Negotiation completes, devices are created,
  nothing crosses the network. It is the right state to sit in while bringing the control plane up.
- **Timeouts:** an unanswered offer is abandoned after 10 seconds with a `bye`. The five second RTP
  silence teardown is **transport-specific and does not apply to `tls-tcp`** - see the milestone 2
  entry under "Build order" for why, and do not reintroduce it here.
- **At most two sessions**, one per direction. A third is `busy`.

## What this tree already gives you

- **`SslHelper.convertToSslSocket(context, socket, deviceId, isDeviceTrusted, clientMode)`** wraps
  an existing `Socket` in a mutually authenticated `SSLSocket`, with the paired certificate loaded
  into the keystore as the only trusted entry. The `tls-tcp` media socket is close to free because
  of it: connect a plain socket to the offerer's port and hand it to this. Note it sets a 10 second
  `soTimeout`, and that `SSLContext` here is pinned to **TLSv1.2** deliberately - a comment records
  that 1.3 broke some older devices.
- **`SslHelper.getCertificateHash(certificate)`** is the SHA-256 you need, but **not in the format
  the wire wants**: it returns lowercase hex, colon-separated, with a trailing colon and no
  `sha256:` prefix. The desktop's lenient comparison would accept it, but PROTOCOL.md says generate
  strictly, and a stricter third implementation would not. Format it properly on the way out.
- **`TrustedDevices.getDeviceCertificate(context, deviceId)`** and `DeviceInfo.certificate` are
  where the pinned peer certificate lives.
- Pairing, discovery, the TLS control link and `NetworkPacket` are all done. None of it should be
  rewritten.
- **There is no DTLS or Conscrypt usage anywhere in this tree.** `dtls-udp` would be entirely new
  work, which is one of the reasons `tls-tcp` is the recommended v1 transport.

## The foreground service, and its trap

`BackgroundService` is a foreground service with `foregroundServiceType="connectedDevice"`, and the
manifest already holds `FOREGROUND_SERVICE`, `FOREGROUND_SERVICE_CONNECTED_DEVICE`, `WAKE_LOCK` and
`RECORD_AUDIO`. There is no `mediaPlayback` type or permission yet.

**`onStartCommand` only calls `startForeground` when the persistent notification is enabled** - a
user-facing preference, checked through `NotificationHelper.isPersistentNotificationEnabled`. Turn
that off and the service is an ordinary background service that the system will stop. An audio
session that assumes it is running inside a foreground service is therefore assuming something the
user can switch off in settings. Whatever holds a session up has to be true regardless of that
preference; decide how before milestone 3, not after the first mysterious mid-stream death.

Two smaller facts from the same method: the typed `startForeground` is only used on API 29 and
above, and `ForegroundServiceStartNotAllowedException` is already caught and swallowed with a
warning, so a failed foreground start is survivable and silent.

**The test phone is API 33, and that limits what it can settle.** Foreground service *types* are
only enforced from Android 14 (API 34), so this device cannot answer whether `BackgroundService` can
take a `mediaPlayback` type on a background-arriving offer - it will happily start a foreground
service either way and prove nothing about the phones that will refuse. Answer the Wi-Fi power save
and CPU-wake questions here in milestone 3 or 4; the Android 14 service-type question needs a device
on 14 or later, or an emulator image, and pretending otherwise will produce a false pass.

`minSdk` is **23**, which is below both `PERFORMANCE_MODE_LOW_LATENCY` (26) and
`WIFI_MODE_FULL_LOW_LATENCY` (29). The test phone at 33 clears both, so a green run there says
nothing about the low end. The clean answer is `Plugin.minSdk`: declare what audiostream
needs and let the plugin simply not load on older devices, rather than scattering version guards
through the audio path.

## Realtime audio rules

These are not a Qt or a PipeWire concern - they are what a callback with a deadline requires on any
platform, and they carry over unchanged. Code in the audio callback must not:

- allocate or free
- take a lock a non-realtime thread can hold (use a lock-free SPSC ring)
- do I/O, log, or touch the network
- call anything that might block, including anything reflective or synchronized

Buffers between the audio callback and the network thread are preallocated at session start and
sized from the negotiated frame duration. If you want a mutex in the callback, the design is wrong -
say so rather than adding one. Underruns from a callback that blocked are heard as clicks and get
diagnosed as "network problems" three milestones later.

## Decisions already made, with reasons

Do not relitigate these without new evidence. The reasoning is in ANDROID_GUIDELINES.md.

- **libopus through the NDK, not `MediaCodec`.** Not for latency: `MediaCodec` has no way to ask for
  packet loss concealment or FEC decode, and the receiver design depends on both. A client built on
  it has no answer to a lost packet except silence, on a transport chosen because it is allowed to
  lose packets.
- **A foreground service, not a background one.** The system stops backgrounded services and there
  is no opt-out. The session attaches to the existing `BackgroundService` rather than adding a
  second permanent notification for one feature - subject to the trap above.
- **`WifiLock` with `WIFI_MODE_FULL_LOW_LATENCY` for the life of the session.** Screen-off Wi-Fi
  power save does not break the stream; it adds bursty arrival jitter, the buffer grows to absorb
  it, and the latency the feature exists for is gone.
- **Buffer encoded packets, not decoded PCM.** Opus carries decoder state between frames, so a late
  packet can only be reinserted before it is decoded.
- **Measure drift on the trend of a long average of buffer fill, not on its level.** The level
  version leaves a standing offset proportional to the drift and turns the loop into a slow
  oscillation. The desktop shipped that first and it limit-cycled at +/- 30 ppm with a 20 minute
  period.
- **On this client, drift is corrected by an occasional resync, not by resampling.** This is a
  deliberate reversal of the "dropping frames is not acceptable" rule above, which the desktop still
  follows; see milestone 4 under "Build order" for the two device findings behind it. The rule stands
  for the desktop and for any client that can retime cheaply. It does not stand here, and the result
  was accepted on listening.
- **A dropped link is normal operation, not a fault.** This runs on a phone over Wi-Fi, so both ends
  are expected to come and go, and the feature has to bring itself back up without the user doing
  anything. Anything that treats a disconnect as terminal - including the current behaviour, where a
  session simply ends and nothing restarts it - is incomplete rather than merely unpolished.
- **Pace any send path off the audio clock, never off a timer.** Measured with `ffmpeg -re` as the
  sender: the receiver's compensator sat pinned at +200 ppm for the whole session.

## Build order

**What the milestones are, and which are done, is decided in
`/home/leocura/conduit/desktop/docs/audiostream/PLAN.md` under "Phone milestones".** The scope of
both halves lives in one file on purpose: split across two trees it drifts, and it did - that plan
spent a while stating this client did not exist while it was playing audio. What follows is this
tree's record of how each step actually went, which is what belongs next to the code. If the two
disagree about *what is done*, PLAN.md is right and this is stale.

Each step ends somewhere the result can be judged. **Do not skip ahead to make an earlier step look
done.**

1. **Done.** Control plane only, `port: 0`, no audio code and no native code, in
   `plugins/audiostream/AudioStreamPlugin.kt`. Verified against the desktop: capabilities read back
   correctly, a `to-peer` offer is answered, the session sits at `"state":"negotiated"` with
   `"peerPort":0` and `"mediaReady":false` past the 10 s offer timeout, the PipeWire sink
   `conduit_<device id>_sink` is created and stays SUSPENDED, and `bye` is handled both ways.
   Exactly two `capabilities` packets cross per connection, which is the echo-once rule holding.
2. **Done.** Media socket, no decoding, in `MediaReceiver.kt` and `RtpPacket.kt`. Measured against
   the desktop with a 440 Hz tone routed into the sink: **5984 packets over ~73 s, 0 lost, 0 late**,
   jitter 2.4-11.8 ms, a steady **100 packets/s** which is exactly `frameMs: 10`. Sequence numbers
   are contiguous by construction of that count - `packetsLost` is expected-minus-received where
   expected comes from the sequence numbers, so 0 *is* the contiguity check. The desktop's rate
   control reads our `stats` and holds 160000, the `low` profile ceiling, which is what a clean link
   should do.

   **The desktop only sends RTP while something is actually playing.** `session.cpp` pumps inside
   `while (ring->readable() >= frames)`, and nothing fills that ring when no application is routed
   to the virtual sink. There is no silence generation. So `received 0` on the phone in the first
   seconds of a session is correct and not a fault, and it is the most misleading thing to walk
   into; a paused stream looks exactly like a dead one from the packet counts alone.

   This collided with PROTOCOL.md's five second RTP teardown and **took the session down every time
   the user paused their music** - the output device then vanished from their sound settings for no
   visible reason. The rule is now transport-specific, in PROTOCOL.md and in `MediaReceiver.kt`: it
   applies to `dtls-udp`, where a datagram socket cannot tell silence from death, and must **not**
   apply to `tls-tcp`, where a broken transport already surfaces as a socket error on both ends. The
   TCP receiver sets `SO_KEEPALIVE` instead, so a peer that vanishes without closing is still
   collected.

   Chasing this through PipeWire node states first was wasted time. `node.pause-on-idle=false` and
   `session.suspend-timeout-seconds=0` look like the fix and are not - the sender's ring is empty
   either way. Do not go back down that path.
3. **Done.** Decode and play, in `OpusDecoder.kt`, `AudioOutput.kt`, `AudioPlayback.kt` and
   `src/main/cpp/`. First audio confirmed audible on the POCO X6 5G. The phone got the fast path -
   `AUDIO_OUTPUT_FLAG_FAST successful`, `performance mode 1`, 480-sample frames, 15376-byte buffer,
   which is `getMinBufferSize` rather than the 4 frames asked for. 1939 packets, 0 lost, 0 late,
   jitter ~2 ms.

   **One `AudioTrack` underrun at startup**, recovered automatically. That is the buffer running dry
   with nothing between the socket and the speaker, and it is precisely what milestone 4 exists to
   fix. Do not chase it as a bug in the decode path.

   The plugin now declares `minSdk = O` (26), because `PERFORMANCE_MODE_LOW_LATENCY` is API 26 and
   the whole point is latency. That is the `Plugin.minSdk` route this file recommends, in use: no
   version guards anywhere in the audio path.
4. Jitter buffer, PLC, FEC, drift, in `JitterBuffer.kt` and `DriftCompensator.kt`. Written and
   measured on a quiet link. **The deliberate hours-long screen-off soak has not been run**, but one
   happened by accident and is the most useful data so far:

   **35 minutes, 213230 packets, 0 lost - and then the link died.** Immediately before it went, the
   desktop was reporting `jitter 393 ms buffer 180 ms`: the RFC 3550 jitter estimate had climbed by
   two orders of magnitude and the phone's buffer had grown to absorb it, which is precisely the
   bursty screen-off arrival pattern ANDROID_GUIDELINES predicts from Wi-Fi power save. The stream
   was still intact at that point - nothing was lost - but the latency the feature exists for was
   long gone.

   It ended with `tls media transport failed` on the desktop and `reason "device-disconnected"` from
   the phone, which is the reason our plugin sends from `onDestroy`. So the phone's **control** link
   dropped and took the plugin with it; the media socket was a casualty, not the cause. Whether that
   is Doze, Wi-Fi power save, or the app being killed is not yet established - and the `WifiLock`
   was held throughout, so it is not sufficient on its own. That is the thing the real soak has to
   pin down.

   **The latency has to be kept in the jitter buffer, and this is not automatic.** A blocking
   `AudioTrack` write fills the track's entire buffer - 15376 bytes, about 80 ms, and
   `getMinBufferSize` will not go below it - and the jitter buffer then runs permanently at **0 ms**.
   Everything still plays, which is what makes it easy to miss: reordering gets no protection, the
   adaptive target has nothing to adapt, and the drift estimator sees a fill that never means
   anything and so reports 0 ppm forever.

   **The fix is `AudioTrack.setBufferSizeInFrames`, not a sleep loop.** Capping the *effective* queue
   at three frames makes the blocking write itself the pacer, at exactly the depth wanted, and the
   low latency path survives it (`performance mode 1` is still granted). Pacing with
   `Thread.sleep` against `playbackHeadPosition` was tried first and is a trap: it consumes very
   slightly slower than packets arrive, so the buffer climbs without bound - measured **390 ms and
   still rising after 18 s**, with drift and correction both pinned at the +200 ppm bound, which is
   exactly the "+200 ppm and nothing wrong with either clock" failure ANDROID_GUIDELINES describes.
   With the cap, depth sits at 20-30 ms against a 20 ms target.

   **`stalled()` must clear the estimator's history and not its output**, and it must fire on an
   `AudioTrack` underrun rather than on an empty buffer. Zeroing the correction steps the playback
   rate, which drift correction may never do. Treating a momentarily empty buffer as a stall is
   worse: the buffer runs a couple of frames deep by design and touches zero routinely between
   arrivals, so the window was wiped before it ever reached its minimum sample count and the
   correction stayed at 0 ppm indefinitely.

   **Do not measure drift from the jitter buffer depth alone - it is quantised to whole frames.** At
   a 20 ms target with 10 ms frames the depth only ever reads 10, 20 or 30 ms, and a least squares
   trend over a three-valued signal manufactures slopes at the 200 ppm bound out of nothing but
   noise. Sample the **total** held audio instead, jitter buffer plus `AudioTrack.queuedFrames`,
   because the track's queue is counted in samples and makes the sum continuous. That one change took
   the reading from a 44-200 ppm swing to a steady **23 ppm** on the same link, which is what a real
   desktop-to-phone clock difference looks like.

   **Two ways the resync valve was found disabled, both worth knowing before touching it:**

   - An early `return` in `updateDrift` on a changed underrun count skipped the resync check as well
     as the measurement. A device that underruns repeatedly therefore lost the one mechanism that
     brings its buffer back, which is exactly the device that needs it. Caught at **310 ms of buffer
     against a 20 ms target, sustained, with `resyncs` still reading 0**. Stall the estimator, never
     the valve.
   - A resync **steps** the fill, and a step read as a slope is hundreds of ppm. Left in the window
     it pinned `clockDriftPpm` at the bound for the next thirty seconds after every resync. Call
     `stalled()` when you resync, for the same reason you call it on an underrun.

   The log line carries `buffer <depth>/<target>ms` because a target that has ratcheted up is
   otherwise invisible and it gates the resync: the target grows from measured jitter, so a jitter
   spike - and screen-off produced a **393 ms** one - can drive it to its 400 ms ceiling, at which
   point a deep buffer is legitimately *below* target and no resync is due. It then shrinks one frame
   per five calm seconds, so it can take minutes to come back.

   Report the **trend term alone** as `clockDriftPpm` and apply trend-plus-level as the correction.
   Reporting the sum made a buffer sitting 30 ms above target look like 60 ppm of drift that did not
   exist, and the field is defined as the clock difference.

   **Drift is taken out by an occasional resync, not by retiming the track.** This reverses
   ANDROID_GUIDELINES, which says to correct continuously with `AudioTrack.setPlaybackParams` and
   that "dropping or duplicating whole frames as a drift strategy is not acceptable - it is
   audible". Two things found on the device overturned that, and the user chose the resync after
   hearing both:

   - **Retiming was audible, badly.** `setSpeed` alone asks for *pitch-preserving* time stretching,
     and Android's stretcher splices pitch periods to do it. At 20 ppm that is supposed to be
     inaudible and is not - it warbles. `setSpeed(r).setPitch(r)` together would be a plain rate
     change instead, which is what the guidelines assumed was happening; that path is untested here
     because the resync made it unnecessary.
   - **Retiming costs the low latency path.** A `PERFORMANCE_MODE_LOW_LATENCY` track is a fast
     track, and this device's fast tracks refuse `setPlaybackParams` outright. Correcting
     continuously meant falling back to `PERFORMANCE_MODE_NONE`. Not correcting keeps
     `performance mode 1`.

   So `DriftCompensator` now only **measures** - it feeds `clockDriftPpm` and decides when a resync
   is due - and `JitterBuffer.resync` drops the accumulated excess in one step once the buffer has
   crept more than `MAX_DRIFT_MS` (120 ms) past its target. At the ~20 ppm measured between this
   desktop and this phone that is **one skip roughly every 90 minutes**, against continuous
   artefacts.

   **Judged by ear and accepted**: the user reports it sounding fine, with occasional artefacts that
   are sparse enough not to matter. That is the verdict that settles this - no measurement here
   could have. The retiming it replaced was rejected the same way.

   **Soak on silence, not on a tone.** DTX is off, so Opus sends the same 100 packets/s either way
   and every number worth measuring - buffer depth, drift, underruns, concealment - is independent of
   amplitude. A tone only makes the soak unbearable for whoever is near the phone. Generate it with
   `ffmpeg -f lavfi -i anullsrc=r=48000:cl=stereo` and check with `volumedetect` that it really is
   silent.
5. **Recover automatically. Do this before the send path.** The target is a phone on Wi-Fi, so a
   link that drops is normal operation and not a fault: the stream has to come back on its own,
   without anyone starting a session by hand. It does not today. A dropped control link unloads the
   plugin, `onDestroy` sends `bye`, the desktop frees the direction, and there it stays - which is
   what stranded a working 35 minute session and left the user with no way back other than the D-Bus
   call.

   The pieces this needs: the desktop remembering that a session was wanted and re-offering when the
   device comes back, since the phone never offers; and the phone tolerating a media socket that
   dies while the control link survives, rather than ending the session. Note the interaction with
   the transport-specific silence rule - a socket error is real and must still tear the media path
   down, it just should not be terminal for the intent to stream.

6. Send path, with the consent and foreground-service-type consequences it brings.

## Conventions

- Every new file starts with the same SPDX header the rest of the tree uses:
  ```kotlin
  /*
   * SPDX-FileCopyrightText: 2026 <name> <email>
   *
   * SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
  */
  ```
- **ASCII only** in source and docs. No em dash, no ellipsis character, no smart quotes, no arrow
  glyphs. Write `-`, `...`, `"`, `->`. Upstream's own `AGENTS.md` asks for this too.
- Comments are sparse. Explain *why*, never *what*.
- Kotlin for new code. Some older plugins are still Java; do not convert them as a side effect of
  unrelated work.
- Read neighbouring code before writing. This codebase has strong local idiom and new code should be
  indistinguishable from what is around it.

## Keeping the docs true

This file is the persistent memory of the fork. A fresh session starts with no context beyond it, so
a stale statement is worse than no statement - it actively misleads. The stale `plugins/README.txt`
in this very tree is what that looks like from the receiving end.

- A build, run or debug gotcha that cost you time goes in here, in the section it belongs to, in the
  same change that discovered it. Not later.
- Record what was **rejected** and why, not only what was chosen. Most rework in a project like this
  is rediscovering a dead end someone already walked down.
- Do not let this grow into a changelog. Edit statements in place so they describe the present. Git
  history is the changelog.
- Do not record what the code already states plainly. This carries the *why*, the traps, and the
  things that are true of the environment rather than of the source.
- Anything that changes the wire is a change to PROTOCOL.md in the desktop repo, in the same commit
  as the code.

## Working style here

- Prefer extending existing infrastructure over adding subsystems. Upstream's `AGENTS.md` asks for
  the same thing, and here it is also just true: the fork already gives you pairing, discovery, the
  TLS control link and certificate pinning.
- When a milestone's criteria are met, say so plainly and stop. Do not add benchmarks, refactors or
  polish it did not ask for.
- Commit only when the user asks. Never `git push` without being asked, and never to `upstream`.
