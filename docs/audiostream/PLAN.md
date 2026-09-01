# audiostream implementation plan

Wire format is fixed in [PROTOCOL.md](PROTOCOL.md). This is the build order.

Phases are ordered so that **every phase ends at something you can run and hear or measure**. No
phase is "write the classes for the next phase". Each has explicit exit criteria; a phase is done
when those hold, and not before.

The primary case is **desktop -> phone (phone as speaker)**. Where a choice trades the two
directions off, the desktop-sends path wins.

## Layout

```
plugins/audiostream/
  CMakeLists.txt
  kdeconnect_audiostream.json
  audiostreamplugin.{h,cpp}        control plane, D-Bus, session lifecycle
  session.{h,cpp}                  one negotiated stream, owns engine + transport
  engine/
    audioengine.h                  backend-neutral interface
    pipewireengine.{h,cpp}         virtual sink + virtual source, realtime callbacks
    pulseengine.{h,cpp}            libpulse-simple fallback
    ringbuffer.h                   lock-free SPSC, header-only
  codec/
    opuscodec.{h,cpp}
    rtp.{h,cpp}                    RFC 3550 pack/unpack, RFC 4571 framing
    jitterbuffer.{h,cpp}
    driftcompensator.{h,cpp}       soxr variable-rate
  transport/
    mediatransport.h               interface
    dtlstransport.{h,cpp}          QDtls over UDP
    tlstransport.{h,cpp}           QSslSocket fallback
  kdeconnect_audiostream_config.qml
  README
```

Rationale for the split: `engine/` is the only code with realtime constraints, `codec/` is pure
functions over buffers and therefore the only part that is cheap to unit test exhaustively, and
`transport/` is the only part that touches sockets and certificates. Keeping those three apart is
what makes the thing testable without a phone in the room.

---

## Phase 0 - Skeleton and handshake - DONE

Plugin that loads, advertises capabilities, and negotiates a session that carries no audio.

- Plugin scaffolding per the checklist in `CLAUDE.md` (all five files, `add_subdirectory`).
- `capabilities` on `connected()`; parse and store the peer's.
- `offer`/`answer`/`bye` state machine with a `Session` object per direction. No media socket yet -
  `answer` is accepted and the session immediately reports "no transport".
- D-Bus surface on `/modules/kdeconnect/devices/<id>/audiostream`: `sessions`, `start(direction)`,
  `stop(sessionId)`, `sessionsChanged`.

**Exit:** `ctest` passes including `pluginloadtest`. Two daemons on the same machine negotiate a
session and log the agreed parameters. `kdeconnect-cli` shows the plugin loaded.

**Shipped**, with the details that were open when the phase was written:

- A negotiated session is accepted and then torn down by *both* ends with `bye(transport-failed)`,
  since neither has a media socket. Offers and answers carry `port: 0`. Rejected: answering
  `accepted: false, reason: no-transport`, which is the tidier protocol move but exercises the
  Phase 3 tls-tcp re-offer path instead of the offer/answer/bye path this phase is about.
- `Session` is a value type held in a `QMap` on the plugin, not a `QObject`. It grows an engine and
  a transport in Phase 1 and 3; nothing needed signals yet.
- At most one session per local direction; a second offer in the same direction is refused `busy`.
- `certFingerprint` is compared against the pinned certificate on both offer and answer. Generated
  strictly (`sha256:` plus uppercase colon-separated hex), compared leniently (case and separators
  stripped).
- `sessions` is a JSON array as `QByteArray`, following `remotesystemvolume`'s `sinks`.
- `stats` is accepted and ignored; there is nothing for it to drive yet.
- `ctest` passes except `notificationstest`, which hangs on this machine with or without the
  plugin - it wants a notification service the test session does not have.

**Trap:** the two `X-KdeConnect-*PacketType` arrays in the `.json` are the capability handshake.
Get them wrong and packets vanish silently with no log line. If the peer never reacts, check these
first, before anything else.

---

## Phase 1 - Audio engine, no network

Samples move in and out of PipeWire. Nothing is encoded or transmitted.

- `PipeWireEngine` creates, on session start:
  - a **virtual sink** node `KDE Connect: <device name>` whose monitor we capture (desktop -> peer)
  - a **virtual source** node `KDE Connect: <device name> (mic)` that we feed (peer -> desktop)
- Nodes appear and disappear with the session; they are never left behind on crash (register a
  cleanup on `Daemon` shutdown and on link loss).
- `RingBuffer<float>` SPSC, preallocated at session start from `frameMs`, wait-free on both ends.
- Realtime callbacks obey the rules in `CLAUDE.md`: no allocation, no locks, no logging, no Qt.
- `PulseEngine` fallback behind the same interface, selected at runtime when PipeWire is absent.

**Exit:** a `audiostream-selftest` helper (built only with `BUILD_TESTING`) that
(a) routes `pw-play` output into our virtual sink and writes the captured audio to a WAV that is
bit-identical to the source, and (b) feeds a WAV into the virtual source and records it back with
`pw-record`. Both with zero xruns over 60 seconds.

**Trap:** this is the phase where a mutex in an audio callback will feel harmless and will not be.
Underruns from a callback that blocked are heard as clicks and diagnosed as "network problems"
three phases later.

---

## Phase 2 - Codec and framing

Pure buffer-to-buffer. Still no sockets.

- `OpusCodec` encode/decode, parameters per the profile table in PROTOCOL.md.
- `Rtp::pack`/`Rtp::unpack` per RFC 3550, and RFC 4571 length framing for the TCP path.
- Fuzz-ish unit tests: malformed headers, extensions present, truncated packets, absurd lengths.
  A malformed RTP packet must never do anything but get dropped.

**Exit:** `audiostreamcodectest` in `tests/` round-trips a known signal through
encode -> pack -> [injected 5% loss, reorder up to 3, duplication] -> unpack -> decode and asserts
segmental SNR above threshold and exact frame count accounting. Runs in under 5 seconds, no network,
no audio device - so it stays in CI forever.

---

## Phase 3 - Transport

Audio crosses the network for the first time.

- `DtlsTransport`: `QDtls` over UDP, both roles. Peer certificate verified against the fingerprint
  pinned at pairing - mismatch is a hard failure, never a prompt.
- Port allocation, bound to the device link's interface, advertised in `offer`/`answer`.
- `TlsTransport` fallback: `QSslSocket`, `TCP_NODELAY`, RFC 4571 framing.
- Automatic fallback: one re-offer with `tls-tcp` after `no-transport`, then give up.
- ufw application rule extended for the media port range (the repo already installs one; extend it,
  do not add a second mechanism).

**Exit:** two desktops on a real LAN. Start a stream from A, hear A's audio on B. Fixed jitter
buffer, no adaptation yet, so it is allowed to sound rough - but it must be continuously
recognisable audio for 10 minutes. Kill the Wi-Fi for 3 seconds and confirm it recovers rather than
wedging. Confirm a deliberately wrong certificate is refused.

---

## Phase 4 - Jitter buffer and drift

This is the phase that decides whether the feature is good or merely exists.

- Adaptive `JitterBuffer`: target from `latencyProfile`, grows on observed jitter, shrinks slowly
  when clean. Late packets dropped, out-of-order reinserted within the window.
- Opus PLC for gaps; inband FEC enabled above 1% loss.
- `DriftCompensator`: 30-second fill-trend estimate driving a soxr fractional ratio, bounded to
  +/- 200 ppm, slewed. Frame drop/duplication as a drift strategy is banned - it is audible.
- `stats` emission every 2 s with the full field set.

**Exit:** a **4-hour soak** desktop-to-desktop with zero drift-induced underruns and
`clockDriftPpm` converged and stable. Measured end-to-end latency (loopback cable or a clap test
against a reference recording) within the PROTOCOL.md budget for each of the three profiles. These
numbers get written into `docs/audiostream/MEASUREMENTS.md` and are the regression baseline.

---

## Phase 5 - User interface

- `kdeconnect_audiostream_config.qml`: default direction, latency profile, auto-start on connect,
  whether to create the virtual source at all.
- Device page entry in `app/qml/`: start/stop per direction, live latency and loss readout, the
  per-stream volume slider from `update`.
- Plasmoid action for the common case: "Play audio on <device>".
- Notification on session start/stop via the existing `kdeconnect.notifyrc` group.
- `pausemusic` interaction: audiostream must not trigger it. Verify explicitly.

**Exit:** a user who has never read this document can start desktop -> phone audio from the Plasma
applet, route Firefox to it in the standard mixer, and stop it again.

---

## Phase 6 - Adaptation and hardening

- Bitrate adaptation driven by `stats`: back off on sustained loss, recover slowly.
- Graceful degradation: link loss, device sleep, peer app killed, audio device hot-unplug, sample
  rate change under us.
- Resource ceilings: refuse a second session in the same direction, cap total sessions.
- Security review pass over the media parser and the DTLS path specifically.

**Exit:** the Phase 4 measurements still hold, plus a degradation matrix in `MEASUREMENTS.md`
showing behaviour at 1/5/15% loss and on interface change. No leaked PipeWire nodes after 100
start/stop cycles or after `SIGKILL` of the daemon.

---

## Phase 7 - Second implementation (separate repo)

Not built here, but the spec is only proven when someone else implements it.

Android (`kdeconnect-android` fork) is the intended first client, and the desktop -> phone direction
is the whole point of the feature:

- receive path first: `AudioTrack` in `PERFORMANCE_MODE_LOW_LATENCY`, or AAudio, plus libopus via
  NDK (`MediaCodec`'s Opus encoder is only guaranteed from API 29 - decode is available from 21, and
  decode is all the primary direction needs)
- foreground service, since the stream must survive screen-off
- send path second: `AudioPlaybackCapture` (API 29+, needs `MediaProjection` consent) or plain mic

Before writing any of it, validate the spec cheaply with `ffmpeg` or `gst-launch` as a third-party
peer against our Phase 3 build. If a standard tool cannot play our stream, the spec is wrong and it
is far cheaper to learn that here than in Kotlin.

---

## Risks, named

| Risk | Where it bites | Response |
|---|---|---|
| Clock drift ignored | Phase 4; sounds perfect for 10 min | Drift is a phase exit criterion with a 4-hour soak, not a later fix |
| Realtime callback does something forbidden | Phase 1; misdiagnosed as network loss in Phase 3 | Rules in CLAUDE.md; selftest asserts zero xruns |
| Reusing the payload channel | Would have looked like the obvious path | Ruled out in PROTOCOL.md with the specific source reasons |
| Android encoder availability | Phase 7 | Bundle libopus via NDK, do not rely on `MediaCodec` |
| Leaked virtual audio nodes | Phase 1, visible to the user forever | Cleanup on shutdown and link loss; 100-cycle test in Phase 6 |
| Scope creep into video | Any phase | Named as a non-goal in PROTOCOL.md |

## Definition of done for v1

Desktop -> phone audio that a person would actually choose over SoundWire: routable per app,
authenticated by pairing they already did, under 50 ms on `low`, and stable for hours. The reverse
direction works and is not an afterthought, but it is the second thing that gets fixed when both
are broken.
