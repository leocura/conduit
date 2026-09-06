# Handoff, 2026-09-05

State of the audiostream Android client at the end of the session that built it.

**`CLAUDE.md` is the source of truth and stays true; this file is a point-in-time summary and will
go stale.** When they disagree, believe `CLAUDE.md`. Read it first - the traps, the reasoning and
the environment facts are all there, and most of what a fresh session would otherwise guess.

## Where it got to

Milestones 1 through 4 of the build order are done and committed. The phone pairs with the desktop,
negotiates a session, receives RTP over TLS, decodes Opus through a bundled libopus, and plays it
through `AudioTrack` with a jitter buffer, packet loss concealment, FEC recovery and drift
correction. **It works and it sounds right** - judged by ear by the user, which is the only way that
question can be settled.

Measured on the last clean runs: tens of thousands of packets with 0 lost, 0 late and 0 concealed,
jitter around 3 ms, buffer tracking its target at 10-30 ms, drift converging to a few tens of ppm.
One accidental 35 minute run carried 213230 packets without losing one.

## What is not done

1. **It does not bring itself back up.** This is the next thing to build and it is milestone 5 in
   `CLAUDE.md`. A phone on Wi-Fi drops; that is normal operation. Today a dropped control link
   unloads the plugin, `onDestroy` sends `bye`, the desktop frees the direction, and nothing ever
   restarts it. That is what ended the 35 minute run, and the only way back was a D-Bus call by
   hand. Needs the desktop to remember that a session was wanted and re-offer, plus the phone
   tolerating a media socket dying while the control link lives.
2. **The deliberate screen-off soak has never been run.** Everything measured was minutes at a desk
   with the screen on, except the accidental run above - which is the most interesting data there
   is, because immediately before the link died the jitter estimate had climbed to **393 ms** and
   the buffer to 180 ms. That is Wi-Fi power save behaving exactly as ANDROID_GUIDELINES predicted.
   The `WifiLock` was held throughout, so **it is not sufficient on its own**.
3. **The two open questions still need a device**, and one of them cannot be answered by this one.
   Foreground service types are only enforced from Android 14 and the test phone is Android 13, so
   whether `BackgroundService` can take a `mediaPlayback` type on a background-arriving offer needs
   a newer device or an emulator image. Do not record a pass from this phone.
4. **The desktop sink only exists while a session is running.** It appears in KDE's output device
   list now, but you cannot select the phone before starting a session and it vanishes when the
   session ends, so it does not really behave like a headphone. Fixing it properly means the desktop
   creating the node when the peer advertises capabilities and starting a session when something
   routes audio to it. Desktop work, not started.

## Driving it

```bash
/home/leocura/speed/audiostream-dev.sh status
```

That is the first thing to run when it has stopped: daemon up or not, devices seen, sink present.
Then `restart`, `start-session`, `log`, `watch`, `sessions`, `phone`. It exists because every
obvious way of checking on the daemon misleads - see "Testing against the desktop" in `CLAUDE.md`.

The phone build is `./gradlew installDebug`, and the app is `io.github.leocura.conduit.debug`,
labelled "Debug Conduit" and carrying the device name "POCO debug".

## The rebrand landed after this was written

The desktop became **Conduit** in its `9eace9576`, and this tree followed: `_conduit._udp`,
ports 8805-8853, media 8828-8853, `applicationId` `io.github.leocura.conduit`. `CLAUDE.md` has the
table and the reasoning. Three things follow from it that will otherwise waste an hour:

- **Everything has to be re-paired.** Both ends have new identities - the desktop's config moved to
  `~/.config/conduit`, the phone's app id changed - so no pairing predates the rename.
- **`ufw` has to be opened on the new range**, `8805:8853` both protocols, or the desktop never
  hears the phone at all. Needs sudo and cannot be done by an agent.
- The old app is still installed under `org.kde.kdeconnect_tp.debug` and is now a different,
  unrelated program. Uninstall it rather than wondering which one is talking.

## Repositories

Nothing has been pushed anywhere, and nothing should be. `kdeconnect-android` has no `origin` by
design. The desktop repo does have one, `github.com/leocura/speed`, and is several commits ahead of
it; its `upstream` is KDE's and is permanently off limits, as is opening any merge request. See the
top of `CLAUDE.md`.

| Repository | Branch | This session's commits |
|---|---|---|
| `~/Development/audiostream-android/kdeconnect-android` | `audiostream` | 7, from `Expose the address a link reaches its device at` to `Stop the resync valve being disabled when it is needed most` |
| `~/speed` | `speed/audio-stream` | 3: the sink visibility fix, the transport-specific silence timeout in PROTOCOL.md, and the dev script |

`master` in the Android fork is untouched at upstream's `23b3b845`.

## Two changes made outside this client

Both are committed in `~/speed` and both were provoked by the client finding them.

- **`PROTOCOL.md`: the RTP silence timeout is now transport-specific.** It applies to `dtls-udp`,
  where a datagram socket cannot tell a quiet peer from a dead one, and must not apply to
  `tls-tcp`, where a broken transport is already a socket error. The desktop only emits RTP while
  something is playing into its sink, so the old rule tore the session down a few seconds after
  every pause.
- **`pipewireengine.cpp`: `PW_KEY_NODE_VIRTUAL` removed**, which is what kept the sink out of
  Plasma's output device list entirely.

## The things that cost the most time

All recorded in `CLAUDE.md` where they belong, listed here so a reader knows they are written down:
the MIUI install restriction, `platforms;android-37` not existing, the missing ufw TCP rule, the
latency living in `AudioTrack` instead of the jitter buffer, and three separate ways the drift loop
was found reading zero or pinned at its bound.
