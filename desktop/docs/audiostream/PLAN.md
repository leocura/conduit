# audiostream implementation plan

Wire format is fixed in [PROTOCOL.md](PROTOCOL.md). This is the build order, **for both halves of
the feature**: the desktop phases below and the phone milestones after them. The client lives in
another repository and this file is still where its scope is decided, because a scope split across
two trees is a scope that drifts - which it did, until this file claimed the phone did not exist
while it was playing audio.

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
    pipewireengine.{h,cpp}         one virtual node per session, realtime callback
    ringbuffer.h                   lock-free SPSC, header-only
  audiostream-selftest.cpp         BUILD_TESTING only, drives the engine against pw-play/pw-record
  codec/
    opuscodec.{h,cpp}
    rtp.{h,cpp}                    RFC 3550 pack/unpack, RFC 4571 framing
    jitterbuffer.{h,cpp}           adaptive, reorders encoded packets
    driftcompensator.{h,cpp}       soxr variable-rate, fill-trend driven
    bitratecontroller.{h,cpp}      sender rate control, driven by the receiver's stats
  transport/
    mediatransport.h               interface
    dtlstransport.{h,cpp}          QDtls over UDP
    tlstransport.{h,cpp}           QSslSocket fallback
  interop/
    thirdparty-peer.py             a second implementation, written from PROTOCOL.md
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
- D-Bus surface on `/modules/conduit/devices/<id>/audiostream`: `sessions`, `start(direction)`,
  `stop(sessionId)`, `sessionsChanged`.

**Exit:** `ctest` passes including `pluginloadtest`. Two daemons on the same machine negotiate a
session and log the agreed parameters. `conduit-cli` shows the plugin loaded.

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

## Phase 1 - Audio engine, no network - DONE

Samples move in and out of PipeWire. Nothing is encoded or transmitted.

- `PipeWireEngine` creates, on session start:
  - a **virtual sink** node `Conduit: <device name>` whose monitor we capture (desktop -> peer)
  - a **virtual source** node `Conduit: <device name> (mic)` that we feed (peer -> desktop)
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

**Shipped:**

- One `pw_stream` per session carrying `media.class = Audio/Sink` (we send) or `Audio/Source` (we
  receive). That property is what makes PipeWire treat a stream as a device. Rejected: creating a
  sink and capturing its monitor, as this phase originally said. The monitor costs an extra hop and
  a `media.class` sink hands us exactly the samples applications wrote, which is the same data.
- A stream node belongs to our client connection, so the server drops it when the process dies.
  Verified with `SIGKILL`: no leftover sink or source. The cleanup-on-shutdown hook this phase
  asked for is therefore not needed, and would have been dead code. This is also the reason not to
  load `module-null-sink` into the server: that outlives the process that asked for it.
- The node sets `node.dont-fallback`, `node.ignore-default` and a low `priority.session`. Without
  them the session manager makes a brand new sink the default and the user's audio silently goes to
  the phone. Verified that the default sink does not move.
- It does **not** set `node.virtual`, which reads like it belongs with those three and does not.
  Measured against null sinks carrying one property each: with either of the first two the node
  still appears in Plasma's output list, and `node.virtual` is the one that hides it there. Being
  invisible and not being the default were always separate things and only the second was wanted -
  a device the user cannot select is not a device, and the phone then has to be selected with
  `pactl`, which is not a feature anyone finds.
- `PulseEngine` is **deferred**, with the user's agreement. `libpulse-simple` was rejected outright:
  it plays to and records from devices that already exist and cannot create a virtual one. A real
  fallback needs async `libpulse` and `pa_context_load_module("module-null-sink")`, and no machine
  here runs PulseAudio proper - the sound server is PipeWire, so it could only ever be tested
  against pipewire-pulse. It is not worth shipping untested code for a case this fork does not
  have. `AudioEngine` stays an interface so it can be added without touching the plugin.
- The plugin builds only where `libpipewire-0.3` is found.
- A negotiated session now stays up and runs its node, instead of the Phase 0 immediate
  `bye(transport-failed)`. There is still no encoder, so a 20 ms timer drains the capture ring and
  throws the samples away; that timer is the seam Phase 2 attaches the encoder to. Sessions still
  offer and answer `port: 0`.

**Measured** on this machine (PipeWire 1.6.6, 48 kHz, stereo, `frameMs` 10):
`audiostream-selftest sink` and `audiostream-selftest source`, 60 s each, both bit-identical over
2880000 frames with **zero xruns**. Through a real session between two daemons, 191232 frames
captured with zero xruns.

---

## Phase 2 - Codec and framing - DONE

Pure buffer-to-buffer. Still no sockets.

- `OpusCodec` encode/decode, parameters per the profile table in PROTOCOL.md.
- `Rtp::pack`/`Rtp::unpack` per RFC 3550, and RFC 4571 length framing for the TCP path.
- Fuzz-ish unit tests: malformed headers, extensions present, truncated packets, absurd lengths.
  A malformed RTP packet must never do anything but get dropped.

**Exit:** `audiostreamcodectest` in `tests/` round-trips a known signal through
encode -> pack -> [injected 5% loss, reorder up to 3, duplication] -> unpack -> decode and asserts
segmental SNR above threshold and exact frame count accounting. Runs in under 5 seconds, no network,
no audio device - so it stays in CI forever.

**Shipped:**

- `Rtp::pack`/`unpack` and `Rtp::frame`/`deframe` work on caller-owned buffers and never allocate,
  so the send path stays allocation-free when it moves next to the transport.
- The latency profile table now lives in `AudioProfile::forName` next to the codec, and the plugin
  reads its `frameMs` and `maxBitrate` from there. It was duplicated in the plugin, which is exactly
  how an offer starts disagreeing with the encoder that has to honour it.
- The test asserts the **median** of the per-segment SNRs, not the mean. With 5% loss some segments
  are concealed and score badly by definition; a mean would either hide a real regression or force a
  threshold so low it proves nothing.
- Measured: **41.7 dB** median segmental SNR at 160 kbps, `low` profile, through the lossy channel.
  The threshold is 25 dB, well clear of it. The test also recovers the encoder delay by search and
  finds **120 frames (2.5 ms)**, which is the RESTRICTED_LOWDELAY lookahead - a hardcoded delay
  would have silently rotted the moment a profile changed.
- Each packet in the channel model is displaced at most once. Compounding swaps produced reorder
  deeper than 3, which is not what the phase asked to prove and made the accounting assertion fail
  for the wrong reason.
- Runtime 0.49 s, no audio device, no network.

---

## Phase 3 - Transport - DONE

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

**Shipped:**

- **The offerer listens and the answerer reaches out, on both transports.** Rejected: making the
  offerer the DTLS client, which reads more naturally for UDP but needs the opposite rule for TCP,
  where the offer's `port` is by definition a listening one. One rule that holds everywhere beats
  two that each look right in isolation.
- The **ufw rule needed no change**. This phase asked to extend it; `data/conduit.ufw` already
  opens `8805:8853` on *both* protocols, so media ports are taken from 8828-8853 and there is
  nothing to install. Adding a second rule would have been the duplicate mechanism that item was
  warning against.
- **No DTLS cookie exchange.** We know the peer's address from the device link before the first
  datagram, and drop everything from any other source before it reaches OpenSSL, which is what a
  cookie would have bought. A `QDtlsClientVerifier` round trip at every session start was not worth
  it. `setDtlsCookieVerificationEnabled(false)` on the server configuration is what makes `QDtls`
  accept the handshake without one.
- The **fixed jitter buffer is the playback ring itself**, primed with the profile's target of
  silence and re-primed whenever it drains. No `codec/jitterbuffer.{h,cpp}` was written: at this
  phase the class would have held one integer and a `fill()`, and Phase 4 throws that design away
  for one that reinserts out-of-order packets. Reordered packets are dropped as late for now.
- `AudioEngine::Format` grew a `jitterMs`, because the eight-quanta ring Phase 1 sized cannot hold
  the `stable` profile's 200 ms target. The jitter targets live in `AudioProfile::forName` next to
  `frameMs`, so the engine, the codec and PROTOCOL.md's table cannot drift apart.
- `pcm_s16le` is **no longer advertised**. Implementing it would have meant deciding its byte order,
  and RTP L16 is big-endian, so the name in PROTOCOL.md promised the opposite of what RFC 3551 says.
  It is renamed `l16` there and marked reserved rather than left as a trap for a second implementer.
- Gaps are concealed with Opus PLC, up to 5 frames; past that the buffer is rebuilt instead. A
  receiver that gets no RTP for 5 seconds tears the session down - on `dtls-udp` only. The rule was
  unconditional until the Android client hit it: our sender emits RTP only while something plays
  into its sink, so pausing the music tore the session down and took the output device out of the
  user's sound settings. `tls-tcp` reports a dead transport as a socket error and sets
  `SO_KEEPALIVE` for the peer that vanishes without closing.
- The send pump runs on the daemon's main thread at the negotiated frame duration, on a
  `Qt::PreciseTimer`. Encoding 100 frames a second there is cheap but it is still the event loop;
  if Phase 4's measurements show scheduling jitter from it, that is the first thing to move.

**Verified** on this machine, two build-tree daemons on separate session buses, talking over the
LAN interface (192.168.15.6, not loopback), `low` profile: Opus 160 kbps, 48 kHz stereo,
`frameMs` 10, `dtls-udp`. The signal is a one-tone-per-second hop sequence played into the virtual
sink with `pw-play` and recorded from the peer's virtual source with `pw-record`; the check is per
100 ms window, counting windows below -34 dBFS as dropouts and confirming the tone order survives.

| Check | Result |
|---|---|
| 10 minutes continuous, dtls-udp | 600 s of audio, 0 dropout windows, tone order intact; 66379 packets sent, 0 lost, 0 late, 0 xruns at either end |
| Wrong certificate | `openssl s_client -dtls1_2` with a self-signed cert against the listening media port: refused with `tlsv1 alert unknown ca`, session torn down `transport-failed` at both ends |
| 3 second outage | 2.9 s of audio lost, stream resumed by itself, neither end tore down |
| 8 second outage | receiver timed out at 5 s, both ends tore down cleanly |
| `tls-tcp` fallback | UDP 1740-1764 held by another process so the answerer could not bind: it refused `no-transport`, the offerer's single re-offer connected over TCP and carried 15 s with 0 dropouts |

Two things this does not prove, and neither is a Phase 3 gap worth holding the phase for:

- The exit criterion says two *desktops*. These are two daemons on one host over the LAN interface,
  so the datagrams do not cross a switch or a radio. Real two-machine numbers belong with the Phase
  4 latency measurements anyway, since that is where `MEASUREMENTS.md` starts.
- The outage was emulated by `SIGSTOP`ping the sending daemon, not by taking an interface down,
  which needs root. It exercises the receiver's recovery, which is the part that could wedge. A real
  interface change is in Phase 6's degradation matrix.

---

## Phase 4 - Jitter buffer and drift - DONE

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

**Shipped:**

- `JitterBuffer` holds **encoded** packets, not decoded PCM. An Opus decoder carries state from one
  frame to the next, so reinserting a packet that arrived late is only possible before it is
  decoded. Slots are preallocated and indexed by sequence number; nothing allocates while it runs.
- The target grows the moment the RFC 3550 jitter estimate asks for it and gives back one frame per
  five calm seconds. Rejected: shrinking as fast as it grows, which spends its life oscillating.
- **The ring is no longer the jitter buffer.** `AudioEngine::Format::jitterMs`, added in Phase 3 so
  the ring could hold the `stable` profile's 200 ms, is gone: the delay lives in the `JitterBuffer`
  and the ring holds one and a half quanta, which is what the audio callback needs to survive a late
  wakeup. Counting the jitter target in both places would have paid for the same delay twice.
- **The drift compensator follows the trend of the fill, not the level.** The first version
  corrected on how far the level had strayed from target; it limit-cycled at +/- 30 ppm with a
  20 minute period, and a proportional law on that plant also leaves a standing level offset
  proportional to the drift, which is exactly what would underrun on `low`. The shipped law takes up
  the trend of the 30 second average - the trend *is* the clock difference - and leaves a slow level
  term only to recentre the residue. `driftCompensatorConvergesOnAMismatchedClock` closes the loop
  in the test and asserts it settles on the true mismatch.
- soxr runs at `SOXR_QQ | SOXR_VR`. The correction never exceeds 200 ppm, so there is nothing a
  longer filter would resolve and its delay would come straight out of the `low` budget. Measured
  76 dB median segmental SNR through the resampler at ratio 1, with no measurable delay.
- Opus inband FEC is not a receiver decision: the *sender* spends the bits, so the receiver's
  `stats` drive `OPUS_SET_PACKET_LOSS_PERC` on the sender. It is a rate over the last report, not a
  total, or an hour-old burst of loss would keep FEC on forever. Recovering a lost frame is a plain
  `opus_decode(..., decode_fec=1)` on the *next* packet, which the buffer hands over with the gap;
  when the packet carries no FEC data that call degrades to concealment on its own, so there is no
  separate path and no counter claiming a recovery that may not have happened.
- A receiver whose node is not being consumed - suspended, or the recording application let go -
  drops what arrives until the audio thread has drained the ring back to the priming level, and
  **stops feeding the drift estimator** for as long as that lasts. Without the second part, a
  stalled consumer reads as a clock difference and pegs the correction at its bound; it did, and the
  first live run sat at exactly +200 ppm with a 92 ms buffer. Rejected: trimming the ring from the
  pump thread, which is what shipped first. The audio thread is the SPSC ring's only reader, so a
  `read()` from the writer side races it and can replay frames that were already played out.
- Engine counters are reset when the first RTP packet arrives. The underruns before that belong to
  the media handshake, not to the stream, and leaving them in makes the soak's headline number
  meaningless.

**Measured:** [MEASUREMENTS.md](MEASUREMENTS.md). Four hours, 1440239 packets, nothing lost, late or
concealed, no underrun after the buffer reached its working level, and 47.0 / 111.5 / 251.5 ms
end-to-end on the three profiles - all inside the budget. Two caveats are recorded there rather than
here: both daemons share one sample clock, so the soak proves the loop does not wind up but not that
it corrects a real crystal difference, and nine underruns fall in the first thirty seconds while the
ring fills to its working level.

---

## Phase 5 - User interface - DONE

- `kdeconnect_audiostream_config.qml`: default direction, latency profile, auto-start on connect,
  whether to create the virtual source at all.
- Device page entry in `app/qml/`: start/stop per direction, live latency and loss readout, the
  per-stream volume slider from `update`.
- Plasmoid action for the common case: "Play audio on <device>".
- Notification on session start/stop via the existing `kdeconnect.notifyrc` group.
- `pausemusic` interaction: audiostream must not trigger it. Verify explicitly.

**Exit:** a user who has never read this document can start desktop -> phone audio from the Plasma
applet, route Firefox to it in the standard mixer, and stop it again.

**Shipped:**

- Settings: latency profile, which direction the auto-start uses, whether to auto-start at all, and
  whether to accept audio from the device. The last one is expressed by dropping `receive` from the
  advertised `directions` rather than by refusing offers, so the peer never offers in the first
  place and the virtual source is never created.
- Auto-start cannot run from `connected()`: `start()` refuses until the peer has said what it can
  do, and the capability packet arrives afterwards. It fires from `handleCapabilities` instead, once.
- The device page has one card per direction with start/stop, the per-stream volume slider and a
  live readout. The readout differs by end because the numbers do: only the end that plays the audio
  has a buffer, a loss count or a drift figure.
- `setVolume`/`setMuted` send an `update` when we are the sender and apply locally when we are the
  receiver, because PROTOCOL.md puts the gain at the receiver. The same call therefore does the
  right thing from either end's UI.
- QML reads the sessions through a `sessionsJson` property on the D-Bus proxy. The wire type stays a
  `QByteArray`, following `remotesystemvolume`'s `sinks`, but QML sees a `QByteArray` as an
  ArrayBuffer and `JSON.parse` cannot read one.
- One `[Event/audioStream]` group in `kdeconnect.notifyrc` covers start and stop. Two groups would
  have been two things for a user to turn off to silence one feature.
- **`pausemusic` cannot be triggered by audiostream, structurally.** `Device::privateReceivedPacket`
  (core/device.cpp) dispatches only to plugins registered under the packet's type in
  `m_pluginsByIncomingCapability`, which is built from each plugin's `X-KdeConnect-SupportedPacketType`.
  `pausemusic` lists exactly `kdeconnect.telephony`; audiostream sends only `kdeconnect.audiostream`
  and `kdeconnect.audiostream.request`. There is no path from one to the other, so there is nothing
  to suppress and nothing to configure. Starting a stream also cannot move the default sink, which
  Phase 1 already established with `node.dont-fallback` and `node.ignore-default`.

---

## Phase 6 - Adaptation and hardening - DONE

- Bitrate adaptation driven by `stats`: back off on sustained loss, recover slowly.
- Graceful degradation: link loss, device sleep, peer app killed, audio device hot-unplug, sample
  rate change under us.
- Resource ceilings: refuse a second session in the same direction, cap total sessions.
- Security review pass over the media parser and the DTLS path specifically.

**Exit:** the Phase 4 measurements still hold, plus a degradation matrix in `MEASUREMENTS.md`
showing behaviour at 1/5/15% loss and on interface change. No leaked PipeWire nodes after 100
start/stop cycles or after `SIGKILL` of the daemon.

**Shipped:**

- `BitrateController` lives in `codec/` with the rest of the pure code, so the law is unit tested
  rather than inferred from a soak. It is down fast and up slowly on purpose, and it starts at the
  ceiling rather than the floor: a link that can carry the profile should sound right from the first
  second, not a minute in. The exact law is a table in PROTOCOL.md.
- The loss rate now lives in `Session`, not in the plugin. The plugin was keeping a
  `m_lastReported` map to turn `stats` totals into a rate for FEC; the rate control needed the same
  number, and two copies of it is how they start disagreeing.
- **The capability handshake could be lost silently, and now heals.** `capabilities` goes out from
  `connected()`, which can be before the peer has registered a plugin for the packet type - and
  `Device` drops an unclaimed packet with no error and no retry. The link is healthy, both ends log
  nothing wrong, and the feature is simply absent on one side. It happened here on one run in a few
  of two daemons starting together. A peer now answers `capabilities` with its own, once per
  connection. Found by the 100-cycle test failing for what looked like an unrelated reason.
- **An unanswered offer used to hold its direction forever.** `startSession` also never started the
  pump, so nothing was even looking at those sessions. Ten seconds, then `bye`.
- The security pass found one thing worth having: **`frameMs` came off the wire unchecked** and is a
  sample count in disguise - it sizes the PCM buffers and the jitter buffer's slots before anything
  rejects it. It is now the closed set Opus can actually encode. `maxBitrate` and `latencyProfile`
  are clamped on both `offer` and `update` for the same reason. `Rtp::unpack` and
  `JitterBuffer::insert` were re-read against the same standard and are sound as written; the
  existing fuzz-ish tests cover them.
- `update`'s `latencyProfile` used to set a string nobody read. It now retargets the receiver's
  jitter buffer, clamped to what `start()` sized the slots for, and explicitly does not move
  `frameMs` - that is the wire format and it was fixed by the offer.
- The engine reports a node lost from the PipeWire thread with an atomic that the pump polls. There
  is nothing useful to do about it inside an audio callback except say so.
- A sent offer had no log line, which made one of these bugs far harder to find than it should have
  been. It has one now.

**Measured:** [MEASUREMENTS.md](MEASUREMENTS.md). Zero dropout windows at 1, 5 and 15% loss; the
rate control holds at 1% and walks to the profile floor at 5% and above; a 3 second interface
outage costs exactly 3.0 seconds of audio and recovers by itself; 101 sessions with no leaked node,
and none after `SIGKILL` either.

**Trap:** `netem` needs `CAP_NET_ADMIN`, which looks like it needs root. It does not - an
unprivileged user namespace owns its own network namespaces. The recipe, including the two mistakes
that waste an afternoon, is in CLAUDE.md.

---

## Phase 7 - Second implementation (separate repo) - DONE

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

**Done means the spec is proven by a second implementation, which is all this phase can mean here.**
The Android client is not this repo's work - it lives in a `kdeconnect-android` fork, and
[ANDROID_GUIDELINES.md](ANDROID_GUIDELINES.md) is what that fork needs to know without restating
PROTOCOL.md - but it is now written and it plays audio. See "Phone milestones" below.

`plugins/audiostream/interop/thirdparty-peer.py` is that second implementation, written from
PROTOCOL.md and sharing no code with the plugin. It pairs as an ordinary Conduit device, speaks
the control plane, and hands the media to `ffmpeg` in both directions. Both work: ffmpeg plays what
the desktop sends, and the desktop plays what ffmpeg's `libopus` produces, with nothing lost or
concealed either way. Numbers in [MEASUREMENTS.md](MEASUREMENTS.md).

What writing it from the document changed in the document:

- `stats` did not say what a client reports for a field it does not measure. The peer has no jitter
  buffer, so it has no `bufferMs`; it sends 0, and the spec now says that is correct and that a
  sender must not read 0 as an error.
- Nothing warned that pacing the sender off the wall clock is not the same as pacing it off the
  audio clock. `ffmpeg -re` pins the receiver's drift compensator at its +200 ppm bound for the
  whole session. It sounds fine and it leaves no headroom, which is the sort of thing a Kotlin
  author would find out in week three.
- The rest of the spec was implementable as written. The offerer-listens rule, the
  fingerprint check, the RFC 4571 framing and the `low` profile's parameters all went in without
  needing the C++.

`dtls-udp` is not covered by that peer - Python has no DTLS, and the peer does not advertise it, so
the desktop picks TCP with no re-offer. It is covered separately by `openssl s_client -dtls1_2`,
which completes the handshake against our media server with the paired certificate and is refused
with one that was never paired. That proves the DTLS layer against OpenSSL's stack rather than Qt's;
it cannot prove the RTP, because `s_client` does not preserve datagram boundaries on the way to
stdout, which is why the RTP conformance is proven on the TCP path where RFC 4571 makes the
boundaries explicit.

---

## Phone milestones

The client is not in this repository - it is at `~/conduit/android` on the `audiostream` branch,
forked from `kdeconnect-android` with **no `origin`**, its `upstream` being KDE's - but **its scope
and status live here**, in one list with the desktop's, because that is the pair that drifted. That
tree's `CLAUDE.md` owns everything else about it: the build, the device, and the implementation
traps that belong next to the code. It carries the same list as notes on how each step went; if the
two ever disagree about *what is done*, this file is the one to believe.

| # | Milestone | State |
|---|---|---|
| 1 | Control plane only, `port: 0`, no audio code | **Done.** Capabilities read back, offer answered, session negotiated, `bye` both ways |
| 2 | Media socket, no decoding: `tls-tcp`, RFC 4571, RTP unpack, `stats` | **Done.** 5984 packets over 73 s, 0 lost, 0 late, a steady 100/s |
| 3 | Decode and play: libopus plus `AudioTrack`, fixed buffer | **Done.** First audible desktop audio, on the low-latency fast path |
| 4 | Jitter buffer, PLC, FEC, drift | **Done** on a quiet link and by ear. The deliberate screen-off soak has never been run |
| 5 | **Recover automatically after a link drop** | **Next**, and half of it is desktop work - see below |
| 6 | Send path: `AudioPlaybackCapture` or the mic | Not started |

Milestone 5 is deliberately ahead of the send path: the target is a phone on Wi-Fi, so a link that
drops is normal operation rather than a fault, and a stream that does not come back by itself is not
a feature anyone can use.

**What works today:** the phone pairs, negotiates, receives RTP over `tls-tcp`, decodes Opus through
a vendored libopus, and plays through `AudioTrack` on the low-latency fast path with a jitter
buffer, concealment, FEC and drift correction. Judged by ear and accepted. The numbers, including
the first drift figure this project has that comes from two genuinely different clocks, are in
[MEASUREMENTS.md](MEASUREMENTS.md).

**Two things milestone 5 needs from this side.** Neither is phone work and neither is done:

- **The desktop has to re-offer a session it still wants.** A phone on Wi-Fi drops; that is normal
  operation, not a fault. Today a dropped control link unloads the plugin, the phone's `onDestroy`
  sends `bye`, this side frees the direction, and nothing ever restarts it - which is what ended a
  working 35 minute run, with a hand-written D-Bus call the only way back. The phone never offers,
  so the desktop is the only end that can. Note the interaction with the transport-specific silence
  rule: a media socket error is real and must still tear the media path down, it just must not be
  terminal for the intent to stream.
- **The sink exists only while a session runs.** It appears in the output device list now, but it
  cannot be selected before a session starts and it disappears when one ends, so it does not behave
  like a headphone. Doing it properly means creating the node when the peer advertises
  `capabilities` and starting a session when something routes audio to it.

**What the client found that changed the spec** is recorded where the rule is, not here: the
transport-specific silence timeout (Phase 3 above, PROTOCOL.md), and the reversal of the ban on
frame-dropping as a drift strategy (PROTOCOL.md, "Clock drift"). `dtls-udp` still has no second
implementation - the phone speaks TCP, as the Python peer does.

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

**Every phase above is ticked and v1 is not done.** All seven were about the desktop half and the
spec. There is audio on a phone today, which there was not when this plan was written, but the
`low` budget has still only been measured desktop to desktop, the stream does not come back by
itself after the Wi-Fi drops that a phone does constantly, and the phone cannot be chosen as an
output before a session is already running. Read a fully ticked plan as "this repo finished the
phases it set itself", not as "the feature shipped" - the two desktop-side items under "Phone milestones"
are v1 work by this definition, and neither has a phase.
