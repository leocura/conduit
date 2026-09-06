# audiostream on Android

Guidance for building the phone half of `audiostream` in a `kdeconnect-android` fork. The desktop
side is done through Phase 6; this is Phase 7's client, and it is **not built in this repo**.

**That client now exists and plays audio.** It is at
`~/Development/audiostream-android/kdeconnect-android`, branch `audiostream`, and its receive path -
control plane, media socket, Opus decode, jitter buffer, concealment, FEC and drift - is written and
accepted by ear. That tree's `CLAUDE.md` is authoritative about the client and carries the traps
worth an afternoon each; this document stays what it was, the desktop-side view a client author
needs, and it is now partly a record of what the device confirmed and what it overturned. Where the
two disagree about Android, believe the tree.

[PROTOCOL.md](PROTOCOL.md) is the contract and this document does not restate it. What is here is
the part a client author would otherwise have to guess: what the reference implementation actually
does at each step, which Android APIs survive the realtime constraint, and which of our design
decisions are transferable rather than PipeWire-specific.

**Two kinds of statement, and they are not equally reliable.** Everything about the wire and about
desktop behaviour was read out of `plugins/audiostream/` and is authoritative. Statements about the
Android tree were checked against a clone at `23b3b845` and are recorded with the fork's own
`CLAUDE.md`, at `~/Development/audiostream-android/kdeconnect-android/CLAUDE.md`, which is the
detailed version. What remains genuinely unsettled is in "Open questions" at the end, and it is now
short: the rest needs a device, not a document.

## Read this first: the desktop is Conduit now, and it cannot see stock KDE Connect

The desktop half stopped being a KDE Connect remix and became its own app, **Conduit**. This is not
cosmetic - it moved discovery and the port range, so a stock `kdeconnect-android` build and a Conduit
desktop are mutually invisible. Until the fork carries the changes below, nothing pairs, no
packet is exchanged, and there is no error message anywhere saying why: the two ends simply never
find each other.

| What | Change it to | Was | Where it lives on Android |
|---|---|---|---|
| mDNS service type | `_conduit._udp` | `_kdeconnect._udp` | the NSD/JmDNS service type constant |
| UDP identity broadcast + TCP | `8805` | `1716` | the LAN link provider's port constants |
| TCP port range | `8805-8853` | `1716-1764` | same |
| audiostream media ports | `8828-8853` | `1739-1764` | the media transport's port search |
| payload transfer ports | `8828-8853` | `1739-1764` | `LanLinkProvider.PAYLOAD_TRANSFER_MIN_PORT`, `SimpleSftpServer.PORT_RANGE` |

Everything else on the wire is **unchanged on purpose**, and the reasons matter because they
constrain what you may rename later:

- **Packet types keep the `kdeconnect.` prefix** - `kdeconnect.audiostream`,
  `kdeconnect.audiostream.request`, and every inherited one (`kdeconnect.battery`,
  `kdeconnect.clipboard`, ...). They are the dialect both trees already speak. Renaming them means
  touching every inherited plugin on both sides at once, for something no user can see. Do not.
- **`protocolVersion` stays 8.** Conduit is not a new protocol version; it is a different network
  identity speaking the same one.
- **Pairing, certificates and the fingerprint rules are untouched.** The desktop generated a fresh
  device id and certificate when its config directory moved, so the phone will see Conduit as a
  device it has never met and must approve it once. That is expected, not a fault.
- **Nothing in the audiostream control plane changed** - `capabilities`, `offer`, `answer`,
  `update`, `stats`, `bye` and every field in [PROTOCOL.md](PROTOCOL.md) are as they were.

The desktop's local identity also changed (D-Bus name `io.github.leocura.conduit`, config in
`~/.config/conduit`, PipeWire nodes `conduit_<id>_{sink,mic}`). None of that crosses the network, so
none of it concerns the client - it is listed here only so a desktop log that says `conduit` is not
mistaken for a different program.

## Never upstream

`kdeconnect-android` is a KDE project, so the rule in `CLAUDE.md` carries over unchanged: fork to a
private `origin`, never push to `invent.kde.org`, never open a merge request, never post to KDE
trackers or lists. Nothing about this work being on a different repository relaxes that.

## Is a background service viable?

**No, and it does not need to be.** A plain background `Service` has been unable to hold a
long-running stream since Android 8: the system stops backgrounded services shortly after the app
leaves the foreground, and there is no configuration that opts out. The stream must survive
screen-off, so it is a **foreground service** or it is nothing.

That is less of an imposition than it sounds, because **KDE Connect Android already runs one**. Its
long-lived service is what keeps the device discoverable and the TLS control link up, and it already
carries a persistent notification. The audio session attaches to that service rather than adding a
second one. Adding a second foreground service would mean a second permanent notification for one
feature, which is the same reasoning that gave `kdeconnect.notifyrc` a single `[Event/audioStream]`
group on the desktop instead of one per direction.

What that costs, concretely:

- **A foreground service type, from Android 14.** The receive direction is `mediaPlayback`; a mic
  send path is `microphone`; `AudioPlaybackCapture` is `mediaProjection`. Each needs the matching
  `FOREGROUND_SERVICE_*` permission in the manifest. If the existing service already declares a
  type, audio adds to it rather than replacing it.
- **An asymmetry that happens to match our priorities.** From Android 12 an app generally cannot
  start a foreground service from the background, and from Android 14 the `microphone` and
  `mediaProjection` types additionally carry while-in-use restrictions. An `offer` arriving over the
  network while the phone is in someone's pocket is exactly a background start. `mediaPlayback` is
  not restricted that way, so **desktop -> phone can start unattended and phone -> desktop probably
  cannot** - the send direction likely needs the user to touch the phone first. This is the primary
  direction anyway, so it costs nothing to accept the asymmetry rather than fight it.
- **Doze.** An app with a running foreground service is exempt from Doze's network restrictions, so
  the control link and the media socket keep working with the screen off. KDE Connect already asks
  for battery optimisation exemption for its own reasons.

**The thing that will actually bite is Wi-Fi power save, not the service model.** With the screen
off the radio parks between beacons, which does not break the stream but adds tens of milliseconds
of arrival jitter in bursts - the jitter buffer grows to absorb it and the latency the feature was
built for is gone. `WifiManager.WifiLock` with `WIFI_MODE_FULL_LOW_LATENCY` (API 29+) is the knob
that exists for this case. Take it for the life of the session and release it with the session; it
costs battery, which is why it is not held all the time.

**Confirmed on the device, and the lock was not enough.** In an accidental 35 minute screen-off run
the jitter estimate climbed from ~2 ms to **393 ms** and the phone's buffer to 180 ms - nothing was
lost, and the latency the feature exists for was gone, exactly as predicted above - with the
`WifiLock` held throughout. Then the control link dropped and took the plugin with it. Whether that
was Doze, power save or the app being killed is still open, and it is what the deliberate soak has
to pin down. Plan for the stream having to come back on its own rather than for preventing this.

A wake lock for the CPU should not be necessary while audio is actually playing, since the audio
server holds one of its own for as long as its mixer is active. That is worth confirming on a real
device with the screen off rather than assuming: an idle-suspended CPU with a full playback buffer
is indistinguishable from a working stream right up until it is not.

## The minimum client

Receive only, `direction: to-peer` offered by the desktop. In this shape the phone:

- advertises `directions: ["receive"]`, `codecs: ["opus"]`, `sampleRates: [48000]`
- answers, never offers
- **never binds a port**, because the offerer listens and the answerer reaches out. No port
  allocation, no firewall question, and NAT never enters into it.

That is a genuinely small client: a JSON state machine, an Opus decoder, a jitter buffer, a drift
correction, and an `AudioTrack`. The send path is a separate piece of work and should not be started
until the receive path holds for hours.

## What the desktop does, precisely

Read out of `plugins/audiostream/audiostreamplugin.cpp`. A client that satisfies these will
negotiate; one that does not will be refused with a reason that is coarse by design and will not say
which field was wrong.

- **The peer is considered capable** when `protocol > 0` and `codecs` and `directions` are both
  non-empty. `transports` is not checked at that point, but a session cannot start without a common
  entry in it, so an empty list means the feature silently never starts.
- **`sampleRates` must contain 48000.** The desktop offers nothing else and refuses an offer of
  anything else. It is not a negotiation.
- **`capabilities` is echoed exactly once per connection**, on receipt, in both directions. Do the
  same. Without it the handshake can be lost with no error on either side; with it echoing more than
  once, the two ends loop forever.
- **`certFingerprint` is generated strictly and compared leniently.** Generated as `sha256:` plus
  uppercase colon-separated hex of the SHA-256 over the certificate. Compared with case folded,
  the `sha256:` prefix stripped and all colons removed, so separators and case are not part of the
  identity. Send the digest of *your* device certificate; check theirs against what you pinned
  at pairing. A mismatch is `denied`, never a prompt.
- **`direction` is from the offerer's point of view** and an unrecognised value is `denied` outright,
  not defaulted.
- **`frameMs` is a closed set** - 5, 10, 20, 40, 60 - checked before it sizes anything. So is the
  channel count, 1 or 2. `latencyProfile` and `maxBitrate` are clamped rather than refused.
- **Transport is chosen from the peer's advertised list**, in the desktop's preference order
  (`dtls-udp`, then `tls-tcp`). A client that advertises only `tls-tcp` gets a TCP offer directly,
  with no refusal and no re-offer. The `no-transport` re-offer path exists for a peer that
  advertised UDP and then could not bind.
- **`port: 0` in an offer** means the offerer has no media socket. Negotiation completes and the
  audio device is created, and nothing crosses the network. It is a legitimate state to sit in while
  bringing a client up, and a useful one: it exercises the whole control plane before any media code
  exists.
- **An unanswered offer is abandoned after 10 seconds** with a `bye`, and a receiver that stops
  getting RTP tears down after 5. Both are on our side too; a client that goes quiet gets dropped.
- **At most two sessions**, one per direction. A third is `busy`.

## Opus: libopus via the NDK, not MediaCodec

`MediaCodec` has an Opus decoder from API 21, so it looks like the free option. It is not usable
here, and the reason is not latency:

**`MediaCodec` cannot express packet loss concealment or in-band FEC decode.** Our receiver design
depends on both. A gap is concealed by calling the decoder with no data, and a packet the sender
marked with FEC is recovered by decoding the *next* packet with the FEC flag set. Neither is a thing
`MediaCodec`'s interface has a way to ask for. A client built on it has no answer to a lost packet
except silence, on a transport chosen specifically because it is allowed to lose packets.

So bundle libopus. This also disposes of the encoder question, since `MediaCodec`'s Opus *encoder*
is only guaranteed from API 29 and the send path would have needed the NDK regardless.

## Output path

`AudioTrack` in `PERFORMANCE_MODE_LOW_LATENCY` (API 26+), or AAudio. Oboe is worth taking rather
than writing either directly: it picks AAudio or OpenSL ES per device and carries the workarounds
for devices whose low-latency path is a fiction.

The realtime rules in `CLAUDE.md` apply unchanged to the audio callback - no allocation, no locks a
non-realtime thread can hold, no I/O, no logging. They are not a Qt or a PipeWire concern; they are
what a callback with a deadline requires on any platform. The handoff from the network thread is the
same lock-free SPSC ring.

Expect the low-latency path to be dropped under you. Screen-off and routing changes (Bluetooth
connecting, a headset going in) can move the stream off the fast path or invalidate the device
entirely. Handle the device-change and error callbacks by rebuilding the stream; if it cannot be
rebuilt, `bye` with `no-audio-device` rather than sitting on a dead track.

## Jitter buffer and drift

These are the two pieces where our Phase 4 findings transfer directly, and where a client author
starting from scratch will lose the most time.

**Buffer encoded packets, not decoded PCM.** An Opus decoder carries state between frames, so a
packet that arrives late can only be reinserted before it is decoded. Buffering PCM makes
reordering impossible and forces you to drop packets you actually received. Preallocate slots
indexed by sequence number and never allocate while it runs.

**Grow the target fast, shrink it slowly.** Ours grows the moment the RFC 3550 jitter estimate asks
and gives back one frame per five calm seconds. Symmetric adaptation spends its life oscillating.

**The receiver owns drift correction, so the phone owns it.** Sender and receiver clocks differ by
tens of ppm; at 50 ppm the buffer moves 180 ms per hour, which is why a naive client sounds perfect
for ten minutes and stutters forever after. Correct on the **trend** of a long average (30 s) of the
buffer fill, because the trend is the clock difference itself. Correcting on the level alone leaves
a standing offset proportional to the drift and turns the loop into a slow oscillation - we shipped
that version first and it limit-cycled at +/- 30 ppm with a 20 minute period.

Bound the correction to +/- 200 ppm and slew it, and never step the playback rate.

**This paragraph used to say that continuous correction with `AudioTrack.setPlaybackParams` was the
cheap mechanism and that dropping frames was not acceptable because it is audible. The device
overturned both halves, and the client does the opposite.** `setSpeed` alone asks for
*pitch-preserving* time stretching, and Android's stretcher splices pitch periods to do it: at
20 ppm it warbles, where it was supposed to be inaudible. `setSpeed(r).setPitch(r)` together would
be a plain rate change and is untested, because the second problem settles it anyway - a
`PERFORMANCE_MODE_LOW_LATENCY` track is a fast track, and this device's fast tracks refuse
`setPlaybackParams` outright, so correcting continuously means giving up the low-latency path that
is the entire point. The client therefore only **measures** drift and drops the accumulated excess
in one step once the buffer has crept ~120 ms past its target: about one skip every 90 minutes at
the 20 ppm really present, judged by ear against continuous artefacts and preferred. PROTOCOL.md
carries the general form of this rule now.

**Do not estimate drift from the jitter buffer depth alone.** At a 20 ms target with 10 ms frames
the depth reads only 10, 20 or 30 ms, and a least-squares trend over a three-valued signal invents
slopes at the 200 ppm bound out of noise. Sample the total held audio - jitter buffer plus
`AudioTrack.queuedFrames`, which is counted in samples and makes the sum continuous. That one change
took the reading from a 44-200 ppm swing to a steady 23 ppm on the same link.

**Keep the latency in the jitter buffer, which is not automatic.** A blocking `AudioTrack` write
fills the track's whole buffer - about 80 ms, and `getMinBufferSize` will not go below it - and the
jitter buffer then runs permanently at 0 ms. Everything still plays, which is what makes it easy to
miss: reordering gets no protection, the adaptive target has nothing to adapt, and the drift
estimator reads 0 ppm forever. Cap the effective queue with `setBufferSizeInFrames` so the blocking
write is the pacer. Pacing with `Thread.sleep` against `playbackHeadPosition` is a trap - it
consumes slightly slower than packets arrive and the buffer climbs without bound.

**Stop feeding the drift estimator whenever the consumer stalls.** If playback is suspended or the
track is not draining, the fill stops meaning what the estimator thinks it means, and a stall reads
as a clock difference and pegs the correction at its bound. Ours did exactly this on its first live
run: +200 ppm with a 92 ms buffer, and nothing wrong with either clock.

## Traps already paid for

From `interop/thirdparty-peer.py`, the second implementation written from PROTOCOL.md alone. These
cost time once already:

- **Pace the send path off the audio clock, never off a timer.** A sender metered by the wall clock
  has a real rate difference from the receiver, and the receiver's compensator spends the session
  pinned at its bound correcting it. Measured with `ffmpeg -re`: +200 ppm, permanently. It sounded
  fine and had no headroom left for the drift the loop exists for. This applies to the phone's send
  path when you get to it.
- **Send every `stats` field, and report 0 for what you do not measure.** A client whose playback
  path has no jitter buffer has no `bufferMs`. 0 is correct and a sender must not read it as an
  error. Only `packetsReceived` and `packetsLost` drive anything on our side.
- **Counters are session totals, never deltas.** The sender turns consecutive reports into a rate.

## Build order

Each step ends somewhere you can tell whether it works, which is the same reason `PLAN.md` is
shaped the way it is.

1. **Control plane only. Done.** Advertise capabilities, answer offers, `bye`. Offer `port: 0` and
   accept it. You have negotiated a session with the desktop and the desktop's UI shows it. No audio
   code.
2. **Media socket, no decoding. Done.** `tls-tcp`, RFC 4571 deframing, RTP unpack, count packets and
   report `stats`. The desktop's rate control is now closing a loop through your client. Log the
   sequence numbers and confirm they are contiguous before trusting anything downstream.
3. **Decode and play. Done.** libopus plus `AudioTrack`, fixed buffer, no adaptation. Allowed to
   sound rough. This is the first point at which you hear the desktop.
4. **Jitter buffer, PLC, FEC, drift. Done**, on a quiet link and by ear. The deliberate screen-off
   soak has still not been run, and it is the only way the Wi-Fi power save and Doze behaviour show
   up properly - soak it on silence rather than a tone, since DTX is off and nothing worth measuring
   depends on amplitude.
5. **Recover automatically, before the send path.** A phone on Wi-Fi drops; the stream has to come
   back without anyone starting a session by hand. This is the step the client is on, and half of it
   is desktop work - see "The phone" in [PLAN.md](PLAN.md).
6. **Send path.** `AudioPlaybackCapture` or the mic, with the consent and foreground-service-type
   consequences that brings.

Steps 1 and 2 can be checked against `interop/thirdparty-peer.py` on a laptop before a phone is
involved at all, which is faster than a Gradle cycle per iteration.

`minSdk` came out at 26 rather than the fork's 23, declared through `Plugin.minSdk` as this document
suggested, because `PERFORMANCE_MODE_LOW_LATENCY` is API 26 and latency is the point. No version
guards anywhere in the audio path.

## Open questions

Three of the four questions this section used to hold are answered, from a clone of
kdeconnect-android at `23b3b845`:

- **`minSdk` is 23**, `compileSdk` and `targetSdk` are 37. That is below both
  `PERFORMANCE_MODE_LOW_LATENCY` (26) and `WIFI_MODE_FULL_LOW_LATENCY` (29), so the low-latency
  story is not universal. It does not need version guards scattered through the audio path: the
  `Plugin` base class has an overridable `minSdk`, so audiostream declares what it needs and simply
  does not load below it.
- **`tls-tcp` for v1 is settled, not merely recommended.** There is no DTLS or Conscrypt usage
  anywhere in that tree, and at `minSdk` 23 no platform DTLS could be relied on regardless, so
  `dtls-udp` would be new work on top of a client that does not exist. The desktop picks the
  transport from the advertised list, so a TCP-only client negotiates with no refusal and no
  re-offer. Head-of-line blocking stays a real cost under loss; measure it against a working client
  and decide then.
- **The existing service is already a foreground service**, `BackgroundService` with
  `foregroundServiceType="connectedDevice"`, and the manifest already carries `WAKE_LOCK` and
  `RECORD_AUDIO`. **But it only calls `startForeground` when the persistent notification preference
  is enabled**, which the user can switch off - and then it is an ordinary background service that
  the system will stop. That preference is now the thing a session's survival actually hangs on, and
  it is a sharper problem than the one this list originally asked about.

What is still open needs a device rather than a document:

- **Can that service take a `mediaPlayback` type on a background-arriving offer**, on the Android
  versions in scope? The claim above is that it can and that `microphone` cannot. If the first half
  is wrong, unattended desktop -> phone does not work and the feature needs the phone unlocked,
  which is a different product. **The test phone cannot answer this**: foreground service types are
  only enforced from Android 14 and it is on 13, so a pass there proves nothing. Needs a newer
  device or an emulator image.
- **Does anything hold the CPU awake** with the screen off besides the audio server's own lock? Not
  answered, and the 35 minute run says the question is real: the link died with the `WifiLock` held
  and nothing established whether it was Doze, power save or the app being killed.
