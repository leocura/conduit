# audiostream wire protocol v1

Bidirectional low-latency audio between a Conduit desktop and a paired device.

This document is the contract. The desktop plugin in `plugins/audiostream/` is the reference
implementation; the Android/iOS clients are consumers of this spec, not of our C++ types. Anything
a second implementer would need to guess is a bug in this document.

## Design position

SoundWire streams desktop audio one way, over its own discovery and its own (unauthenticated)
transport, into a dedicated app. We do better on three axes and deliberately worse on none:

1. **Bidirectional.** Desktop -> device (phone as a wireless speaker, the primary case) and
   device -> desktop (phone as a wireless microphone or audio source).
2. **Routable, not global.** The desktop side is a *virtual PipeWire sink*, not a capture of the
   default output. Users route individual applications to it from any standard mixer. The reverse
   direction is a *virtual source*, so phone audio appears as a normal microphone to every desktop
   app with no per-app support.
3. **Authenticated by the existing pairing.** The media socket is DTLS, mutually authenticated
   against the certificates already pinned by Conduit pairing. No new trust decision is ever
   presented to the user, and there is no unauthenticated port.

## Two planes

| Plane | Transport | Carries |
|---|---|---|
| Control | Existing Conduit TLS control socket, JSON `NetworkPacket` | capability advertisement, session offer/answer, mid-session updates, statistics, teardown |
| Media | Dedicated DTLS-over-UDP socket (fallback: TLS-over-TCP) | RTP-framed Opus |

The control plane is reliable and already encrypted, so it carries everything that must not be
lost. The media plane is lossy by design and carries nothing whose loss matters beyond one frame.

## Control plane

Packet types:

- `kdeconnect.audiostream` - state and events: `capabilities`, `answer`, `stats`
- `kdeconnect.audiostream.request` - requests: `offer`, `update`, `bye`

Either side may offer, so both sides send *and* receive both types: **both** types go in **both**
arrays of `kdeconnect_audiostream.json` (`X-KdeConnect-OutgoingPacketType` and
`X-KdeConnect-SupportedPacketType`), or packets are dropped before the plugin sees them. A receiver
dispatches on `event` alone; the split between the two types exists for the capability handshake,
not for routing.

Every body carries `"event"`. Unknown events are ignored, not errors - that is the forward
compatibility rule.

### `capabilities`

Sent unsolicited from `connected()`, by both sides. Presence of this packet *is* the feature
handshake; a peer that never sends it does not support audiostream.

**A peer that receives `capabilities` answers with its own, once per connection.** The unsolicited
one can go out before the other side has registered a plugin for the packet type, and the inherited
`Device` dispatch drops a packet nobody claims silently - no error, no retry, and the feature is then simply absent on
one side of an otherwise healthy link. Answering heals that whichever side lost it, and the "once"
is what stops the two ends echoing each other forever. This was not a theoretical race: it happened
on one run in a few of two daemons starting together.

```json
{
  "event": "capabilities",
  "protocol": 1,
  "codecs": ["opus"],
  "directions": ["send", "receive"],
  "transports": ["dtls-udp", "tls-tcp"],
  "sampleRates": [48000],
  "maxChannels": 2,
  "role": "desktop"
}
```

`opus` is the only codec any implementation has to support. The name `l16` is reserved for the
uncompressed fallback and nothing implements it; a peer must not offer it. It was called
`pcm_s16le` here until it became clear that RTP L16 (RFC 3551, payload types 10 and 11) is
**big**-endian, so the old name promised the wrong byte order to anyone who implemented from it.

`protocol` is this document's version and is independent of the device protocol version
(currently 8), which we do not touch. A peer advertising a higher `protocol` must still be
negotiable at the lower of the two.

`directions` is from the *sender's* point of view: `send` means it can originate audio, `receive`
means it can play audio it is given. A phone acting purely as a speaker advertises `["receive"]`.
This is also where a user's choice not to be sent audio is expressed: the desktop drops `receive`
from the list rather than accepting offers and refusing them, so the peer never offers.

### `offer`

Sent on `kdeconnect.audiostream.request` by whichever side initiates. Either side may initiate.

```json
{
  "event": "offer",
  "sessionId": "c1f0e3a4-...",
  "direction": "to-peer",
  "codec": "opus",
  "sampleRate": 48000,
  "channels": 2,
  "frameMs": 10,
  "transport": "dtls-udp",
  "port": 8828,
  "certFingerprint": "sha256:3A:7B:...",
  "latencyProfile": "low",
  "fec": true,
  "maxBitrate": 192000,
  "streamName": "Firefox"
}
```

- `direction` is `to-peer` (offerer sends audio) or `from-peer` (offerer wants to receive).
- `port` is where the **offerer** is already listening. It listens before sending the offer, so no
  race exists. Port `0` means it has no media socket at all: negotiation completes and the audio
  devices are created, but nothing crosses the network.
- `frameMs` must be one of **5, 10, 20, 40, 60** - the frame durations Opus encodes, minus the
  2.5 ms an integer field cannot express. Anything else is refused `unsupported-codec`. It is a
  closed set rather than a range because the value sizes buffers on the receiving side before
  anything has had a chance to reject it.
- `certFingerprint` is the SHA-256 of the offerer's device certificate. It is redundant with
  what the receiver already has pinned from pairing, and that is the point: the receiver **must**
  compare it and abort on mismatch. It costs nothing and closes a whole class of confusion attack.
- `latencyProfile` is advisory; it sets the jitter buffer target, not the wire format.
- `streamName` is a UI hint only.

Simultaneous offers in opposite directions are two independent sessions, not a conflict. There are
**at most two sessions between a pair of devices**, one per direction; a third offer is refused
`busy`. An offer that gets no answer within **10 seconds** is abandoned by the offerer, which sends
`bye` and frees the direction. Without that, one lost answer holds a direction until the link drops.

### `answer`

```json
{
  "event": "answer",
  "sessionId": "c1f0e3a4-...",
  "accepted": true,
  "codec": "opus",
  "sampleRate": 48000,
  "channels": 2,
  "frameMs": 10,
  "transport": "dtls-udp",
  "port": 8829,
  "certFingerprint": "sha256:9E:04:...",
  "reason": ""
}
```

The answerer may narrow but never widen the offer: it picks from what was offered. If it cannot
satisfy the offer it replies `accepted: false` with a machine-readable `reason`
(`unsupported-codec`, `no-transport`, `busy`, `denied`, `no-audio-device`). The reason set is
closed and therefore coarse: `unsupported-codec` covers any media parameter that cannot be
satisfied, including sample rate, channel count and frame duration. After a `no-transport` refusal
the offerer may re-offer **once**, with `transport: "tls-tcp"` and a fresh `sessionId`, and gives up
after that.

`port` in an answer is the answerer's own media port, and it is not a second place to connect to:
the answerer always reaches out, never listens. On `dtls-udp` it is the UDP port the answerer sends
from, which the offerer may use to filter. On `tls-tcp` it is `0`, because a TCP client's source
port is nobody's business.

### `update`

Mid-session changes, either direction, all fields optional:

```json
{ "event": "update", "sessionId": "...", "volume": 0.6, "muted": false, "maxBitrate": 96000, "latencyProfile": "balanced" }
```

`volume` is a linear 0.0-1.0 gain applied by the *receiver* before playback. It is deliberately not
the device's system volume - it is a per-stream gain, so it does not fight the `systemvolume`
plugin.

`maxBitrate` is a ceiling, not a rate: the sender's rate control follows it down and never climbs
above it again. `latencyProfile` retargets the **receiver's jitter buffer** and nothing else - in
particular it does not move `frameMs`, which is the wire format and was fixed by the offer. A
receiver that cannot hold the new target keeps the largest one it sized its buffer for.

### `stats`

Sent by the receiver roughly every 2 seconds. This replaces RTCP receiver reports; the control
channel is already reliable and low-rate, so a second RTCP socket would be pure cost.

```json
{
  "event": "stats",
  "sessionId": "...",
  "packetsReceived": 19834,
  "packetsLost": 12,
  "packetsLate": 3,
  "jitterMs": 4.1,
  "bufferMs": 38.0,
  "concealedMs": 120.0,
  "clockDriftPpm": 27.4
}
```

The sender drives adaptive bitrate from this. It is also what the UI shows and what the soak test
asserts on.

Every counter is a **session total**, never a delta. The sender turns consecutive reports into a
loss rate itself; a total is idempotent under a lost or duplicated report, and it lets a sender that
has just restarted its accounting tell the difference.

Every field is required, but a receiver reports **0** for anything it does not measure - a client
whose playback path has no jitter buffer has no `bufferMs` to report and must still send the field.
A sender must therefore never read 0 as an error or as a reason to act; only `packetsReceived` and
`packetsLost` drive anything.

### Rate control

The loss rate over the last report drives both the encoder's FEC and its bitrate, inside the
profile's range:

| Loss over the last report | What the sender does |
|---|---|
| below 1% | after five consecutive clean reports, one step up of an eighth of the range |
| 1% to 5% | holds, and turns inband FEC on |
| 5% or more | multiplies the rate by 0.75 at once, floor at the profile's minimum |

Down fast and up slowly, deliberately: backing off costs a little quality on a link that is already
losing packets, while probing upward costs packets on a link that was working. One report covers
about two seconds, which is the averaging - a single dropped packet cannot move the rate, and a link
losing 5% of two seconds of audio is not having a blip. A sender starts at the ceiling rather than
at the floor, because a link that can carry the profile should sound right from the first second.

### `bye`

```json
{ "event": "bye", "sessionId": "...", "reason": "user-stopped" }
```

Reasons: `user-stopped`, `device-disconnected`, `transport-failed`, `no-audio-device`, `error`.
The media socket is closed immediately after.

**The RTP silence timeout is transport-specific.** On `dtls-udp` a receiver that stops getting RTP
without a `bye` must time out after 5 seconds and tear down anyway: a datagram socket carries no
connection state, so a peer that has died is indistinguishable from one that has gone quiet, and
without the timer a dead session is never collected.

On `tls-tcp` a receiver **must not** apply that timeout. TCP already carries the connection state
the timer exists to infer - a broken transport surfaces as a socket error on both ends at once - and
a sender is under no obligation to produce RTP it does not have. The reference sender emits packets
only while samples are arriving at its virtual sink, so a user pausing their music stops the stream
for as long as they like. A receiver that tore the session down for that would take the audio device
out of the sender's mixer a few seconds after every pause, which is what this rule was found to do
before it was made transport-specific. A TCP receiver should set `SO_KEEPALIVE` instead, so that a
peer which vanishes without closing is still collected eventually.

## Media plane

### Roles and ports

**The offerer listens and the answerer reaches out**, for both transports. It is the only role rule
there is, it does not depend on which way the audio flows, and it is the same rule the control plane
already implies by putting a listening port in the offer. On `dtls-udp` that makes the offerer the
DTLS server; on `tls-tcp` it makes the offerer the TLS server.

Media ports are taken from **8828-8853**, the top of the range the Conduit ufw rule already opens
(`8805:8853`, both protocols). Nothing new has to be opened in a firewall for audio to work, which
is the reason the range was not chosen freely. The first free port in it is taken; an implementation
that finds none refuses the offer with `no-transport`.

The core payload channel (`UploadJob`, `CompositeUploadJob`) searches the same 8828-8853 on TCP, as
it did upstream where payload and media shared 1739-1764. That is not an oversight: both ends search
for a free port, so a file transfer running during a session simply pushes the other's bind one port
along, and one documented range beats two that a firewall rule has to track separately.

The range is Conduit's own, not KDE Connect's 1714-1764: discovery is `_conduit._udp` on port 8805,
so a Conduit peer is invisible to stock KDE Connect and cannot collide with it on a shared machine.
The **packet type names keep the `kdeconnect.` prefix** - they are the dialect the Android client
inherits from kdeconnect-android, and renaming them would break every inherited plugin (battery,
clipboard, share, notifications) unless the phone changed in lockstep, for no gain a user can see.
The identity break lives at discovery, where it does the work.

Sockets are bound to the address of the interface the device link is on, never to `0.0.0.0`.

### Framing

**RTP, RFC 3550**, with Opus payload per **RFC 7587**. This is not gratuitous standards worship: it
means Wireshark decodes our stream out of the box, `ffmpeg`/`gst-launch` can act as a test peer,
and a third-party client author has a spec we did not write to follow.

- Payload type: `96` (dynamic) for Opus. `10`/`11` stay reserved for the L16 fallback that nothing
  implements; a receiver drops any other payload type.
- RTP timestamp clock is **48000 Hz for Opus regardless of the encoder's internal rate** (RFC 7587).
- One Opus frame per RTP packet. At `frameMs: 10` that is 100 packets/sec/direction.
- SSRC is random per session and stable for its lifetime.
- Marker bit set on the first packet after a silence gap.
- No RTP header extensions, no CSRCs, no padding, no RTCP. A receiver must still tolerate and skip
  all of them if a sender uses them, and must drop - never repair - a packet whose header does not
  add up.

Over TCP the same RTP packets are length-prefixed with a 16-bit big-endian length, per **RFC 4571**.

### Security

DTLS 1.2 or better, via Qt's `QDtls`. Both sides present their existing device certificate and
**must** verify the peer's against the fingerprint pinned at pairing time. A peer certificate that
does not match the paired device's is a hard failure - not a prompt, not a warning. Verification is
done twice over: the pinned certificate is the only accepted CA, and the certificate the handshake
ends up with is compared against it byte for byte.

There is **no DTLS cookie exchange**. A cookie defends a server against a flood from a spoofed
source address; we already know the peer's address from the device link before the first datagram
arrives, and datagrams from anywhere else are dropped before they reach the TLS stack. Requiring a
`HelloVerifyRequest` round trip on top of that would cost latency at every session start and buy
nothing.

There is no SRTP. DTLS encrypts the datagrams themselves, which is sufficient here and avoids a
separate keying exchange. The media socket carries nothing but RTP; it accepts no control input, so
its attack surface is the DTLS stack plus a fixed-size parser.

Everything a session is built from comes off the wire, so **the offer's numbers are checked before
they size anything**. `frameMs` is the one that matters: it is a sample count in disguise, and the
receiver allocates from it. The check is the closed set above, not a range, and it happens before
the engine is started.

What the design does *not* defend against, deliberately: an attacker who can spoof the peer's source
address can send a datagram before the real peer does, and the offerer latches its port. The
handshake then never completes and the session tears down after its deadline. Someone in that
position can drop the peer's packets anyway, so a cookie exchange would not change the outcome - it
is a denial of service either way, and never a way in, because the handshake still has to end at the
pinned certificate.

Bind media sockets to the same interface the device link is on. Never `0.0.0.0` when the link is on
a known interface.

### Codec parameters

| Profile | Opus mode | frameMs | Bitrate | Jitter target |
|---|---|---|---|---|
| `low` | `RESTRICTED_LOWDELAY` | 10 | 96-160 kbps | 20 ms |
| `balanced` | `AUDIO` | 20 | 128-192 kbps | 60 ms |
| `stable` | `AUDIO` | 20 | 96-160 kbps | 200 ms |

The bitrate column is the range the rate control moves in, not a preference. The top of it is the
`maxBitrate` a fresh offer carries, and the bottom is where a lossy link parks.

Inband FEC on when `fec: true` and reported loss exceeds 1%. DTX stays **off** - it saves bandwidth
we do not need and complicates the receiver clock.

### Latency budget

Target for `low` on a quiet 5 GHz LAN, desktop -> phone:

| Stage | Budget |
|---|---|
| PipeWire capture quantum | 10 ms |
| Opus encode | 3 ms |
| Network | 1-5 ms |
| Jitter buffer | 20 ms |
| Decode + playback buffer | 15 ms |
| **Total** | **~45-50 ms** |

The playback buffer is one and a half quanta. It holds only what the audio callback needs to survive
a late wakeup; the jitter target is the jitter buffer's and is not counted twice.

`balanced` lands near 120 ms, `stable` near 250 ms. Measured numbers, and the conditions they were
taken under, are in [MEASUREMENTS.md](MEASUREMENTS.md). Phase 6 must not regress them.

### Clock drift

Sender and receiver clocks differ by tens of ppm. At 50 ppm the buffer drains or overflows by
180 ms per hour, which is why naive implementations sound fine for ten minutes and then stutter
forever.

**Pace the sender off its audio clock, not off the wall clock.** A sender that meters packets with a
timer instead of with the device that produced the samples has a real rate difference from the
receiver, and the receiver's compensator will spend the whole session pinned at its bound correcting
it. Measured with `ffmpeg -re` as the sender: +200 ppm, permanently. It still sounded right, but
there was no headroom left for the drift the loop actually exists for.

The receiver averages its playback buffer fill over a long window (30 s) and takes up the **trend**
of that average, which is the clock difference itself, as a fractional resampling ratio (soxr
variable-rate). A residual level term recentres what is left, slowly. Correcting on the level alone
does not work: it leaves a standing offset proportional to the drift, and the lag of the average
that measures it turns the loop into a slow oscillation - which is what happened before this was
written down. Corrections are bounded to +/- 200 ppm and slewed, never stepped. Drift is reported as
`clockDriftPpm` in `stats`, positive when the sender's clock runs fast relative to the receiver's.

**How a receiver takes the drift out is its own business, and continuous resampling is not always
available.** This document used to require it and forbid dropping or duplicating whole frames as
audible; the Android client overturned that on the device. Android's pitch-preserving time stretch
warbles at 20 ppm where it is supposed to be inaudible, and asking a low-latency `AudioTrack` for
any playback rate at all costs the fast path outright. It drops the accumulated excess in one step
once the buffer has crept past its target instead - at the ~20 ppm measured between a desktop and a
phone, about one skip every 90 minutes, which the user judged by ear against continuous artefacts
and preferred. Correct continuously where the platform allows it, as the desktop does with soxr;
where it does not, an occasional resync beats a permanent artefact. What is **not** negotiable is
that the correction never steps the playback rate and that `clockDriftPpm` reports the trend term
alone - a receiver that reports its level offset as drift is reporting a number this field does not
mean.

## Non-goals for v1

- Video, or any A/V sync. This is an audio link.
- Multi-device fan-out (one desktop to several speakers). The protocol does not forbid it; the
  implementation does not attempt it.
- Internet/relay operation. LAN only, same as the rest of Conduit.
- Replacing `systemvolume` or `mpriscontrol`. This plugin moves samples; those plugins keep owning
  volume and transport control.
