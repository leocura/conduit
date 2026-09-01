# audiostream wire protocol v1

Bidirectional low-latency audio between a KDE Connect desktop and a paired device.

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
   against the certificates already pinned by KDE Connect pairing. No new trust decision is ever
   presented to the user, and there is no unauthenticated port.

## Two planes

| Plane | Transport | Carries |
|---|---|---|
| Control | Existing KDE Connect TLS control socket, JSON `NetworkPacket` | capability advertisement, session offer/answer, mid-session updates, statistics, teardown |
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

```json
{
  "event": "capabilities",
  "protocol": 1,
  "codecs": ["opus", "pcm_s16le"],
  "directions": ["send", "receive"],
  "transports": ["dtls-udp", "tls-tcp"],
  "sampleRates": [48000],
  "maxChannels": 2,
  "role": "desktop"
}
```

`protocol` is this document's version and is independent of the KDE Connect protocol version
(currently 8), which we do not touch. A peer advertising a higher `protocol` must still be
negotiable at the lower of the two.

`directions` is from the *sender's* point of view: `send` means it can originate audio, `receive`
means it can play audio it is given. A phone acting purely as a speaker advertises `["receive"]`.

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
  "port": 1740,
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
  devices are created, but nothing crosses the network. Same meaning in `answer`. This is what the
  desktop offers until the transport lands.
- `certFingerprint` is the SHA-256 of the offerer's KDE Connect certificate. It is redundant with
  what the receiver already has pinned from pairing, and that is the point: the receiver **must**
  compare it and abort on mismatch. It costs nothing and closes a whole class of confusion attack.
- `latencyProfile` is advisory; it sets the jitter buffer target, not the wire format.
- `streamName` is a UI hint only.

Simultaneous offers in opposite directions are two independent sessions, not a conflict.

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
  "port": 1741,
  "certFingerprint": "sha256:9E:04:...",
  "reason": ""
}
```

The answerer may narrow but never widen the offer: it picks from what was offered. If it cannot
satisfy the offer it replies `accepted: false` with a machine-readable `reason`
(`unsupported-codec`, `no-transport`, `busy`, `denied`, `no-audio-device`). The reason set is
closed and therefore coarse: `unsupported-codec` covers any media parameter that cannot be
satisfied, including sample rate, channel count and frame duration. On `dtls-udp` refusal
the offerer may re-offer once with `transport: "tls-tcp"`.

### `update`

Mid-session changes, either direction, all fields optional:

```json
{ "event": "update", "sessionId": "...", "volume": 0.6, "muted": false, "maxBitrate": 96000, "latencyProfile": "balanced" }
```

`volume` is a linear 0.0-1.0 gain applied by the *receiver* before playback. It is deliberately not
the device's system volume - it is a per-stream gain, so it does not fight the `systemvolume`
plugin.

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

### `bye`

```json
{ "event": "bye", "sessionId": "...", "reason": "user-stopped" }
```

Reasons: `user-stopped`, `device-disconnected`, `transport-failed`, `no-audio-device`, `error`.
The media socket is closed immediately after; a receiver that stops getting RTP without a `bye`
must time out after 5 seconds and tear down anyway.

## Media plane

### Framing

**RTP, RFC 3550**, with Opus payload per **RFC 7587**. This is not gratuitous standards worship: it
means Wireshark decodes our stream out of the box, `ffmpeg`/`gst-launch` can act as a test peer,
and a third-party client author has a spec we did not write to follow.

- Payload type: `96` (dynamic) for Opus, `10`/`11` (static L16) for the PCM fallback.
- RTP timestamp clock is **48000 Hz for Opus regardless of the encoder's internal rate** (RFC 7587).
- One Opus frame per RTP packet. At `frameMs: 10` that is 100 packets/sec/direction.
- SSRC is random per session and stable for its lifetime.
- Marker bit set on the first packet after a silence gap.
- No RTP header extensions, no CSRCs, no padding, no RTCP. A receiver must still tolerate and skip
  all of them if a sender uses them, and must drop - never repair - a packet whose header does not
  add up.

Over TCP the same RTP packets are length-prefixed with a 16-bit big-endian length, per **RFC 4571**.

### Security

DTLS 1.2 or better, via Qt's `QDtls`. Both sides present their existing KDE Connect certificate and
**must** verify the peer's against the fingerprint pinned at pairing time. A peer certificate that
does not match the paired device's is a hard failure - not a prompt, not a warning.

There is no SRTP. DTLS encrypts the datagrams themselves, which is sufficient here and avoids a
separate keying exchange. The media socket carries nothing but RTP; it accepts no control input, so
its attack surface is the DTLS stack plus a fixed-size parser.

Bind media sockets to the same interface the device link is on. Never `0.0.0.0` when the link is on
a known interface.

### Codec parameters

| Profile | Opus mode | frameMs | Bitrate | Jitter target |
|---|---|---|---|---|
| `low` | `RESTRICTED_LOWDELAY` | 10 | 96-160 kbps | 20 ms |
| `balanced` | `AUDIO` | 20 | 128-192 kbps | 60 ms |
| `stable` | `AUDIO` | 20 | 96-160 kbps | 200 ms |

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
| Decode + playback buffer | 10 ms |
| **Total** | **~45-50 ms** |

`balanced` lands near 120 ms, `stable` near 250 ms. These are the numbers Phase 4 must measure and
Phase 6 must not regress.

### Clock drift

Sender and receiver clocks differ by tens of ppm. At 50 ppm the buffer drains or overflows by
180 ms per hour, which is why naive implementations sound fine for ten minutes and then stutter
forever.

The receiver tracks jitter buffer fill over a long window (30 s) and applies a fractional resampling
ratio (soxr variable-rate) to nudge it back to target. Corrections are bounded to +/- 200 ppm and
slewed, never stepped. Drift is reported as `clockDriftPpm` in `stats`. Discarding or duplicating
whole frames as a drift strategy is not acceptable - it is audible.

## Non-goals for v1

- Video, or any A/V sync. This is an audio link.
- Multi-device fan-out (one desktop to several speakers). The protocol does not forbid it; the
  implementation does not attempt it.
- Internet/relay operation. LAN only, same as the rest of KDE Connect.
- Replacing `systemvolume` or `mpriscontrol`. This plugin moves samples; those plugins keep owning
  volume and transport control.
