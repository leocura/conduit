# audiostream wire protocol v1

The contract between the two halves. `desktop/plugins/audiostream/` is the reference
implementation; clients implement this document, not our types. **Anything a second implementer
would have to guess is a bug here.** When code and this file disagree, the code wins and this file
is the bug.

Changes to anything on this page ride in the same commit as the code implementing them. A rule
changed here and nowhere else has shipped a bug twice.

## Identity

Conduit is not KDE Connect and the two are mutually invisible. Both ends must agree on all of this.

| | Value | Was, upstream |
|---|---|---|
| Discovery | `_conduit._udp`, UDP 8805 | `_kdeconnect._udp`, 1716 |
| Link TCP range | 8805-8853 | 1716-1764 |
| Media + payload transfer | 8828-8853, first free port | 1739-1764 |
| Firewall | `8805:8853` both protocols (`desktop/data/conduit.ufw`) | |
| `protocolVersion` | **8**, unchanged and not ours to bump | |
| Packet type prefix | **`kdeconnect.`**, deliberately kept | |

The `kdeconnect.` prefix stays because it is the dialect every inherited plugin on both ends already
speaks (battery, clipboard, share, notifications). Renaming needs both trees to change in lockstep
for something no user can see. Local names (D-Bus `io.github.leocura.conduit`, config
`~/.config/conduit`, PipeWire nodes `conduit_<id>_{sink,mic}`) cross no wire and bind no client.

Media and payload transfer share 8828-8853. Both search for a free port, so a file transfer during
a session pushes the other's bind one port along.

## Planes

| Plane | Transport | Carries |
|---|---|---|
| Control | the existing TLS control socket, JSON `NetworkPacket` | capabilities, offer/answer, update, stats, bye |
| Media | DTLS over UDP, or TLS over TCP | RTP-framed Opus |

**The payload channel is not usable for media.** `UploadJob::uploadNextPacket` closes the input as
soon as `bytesAvailable() <= 0`, so a live capture that drains tears the stream down, and TCP
head-of-line blocking turns one lost frame into a multi-hundred-ms gap.

## Control plane

Two packet types, and **both go in both arrays** (`X-KdeConnect-OutgoingPacketType` and
`X-KdeConnect-SupportedPacketType`, or the Kotlin `outgoingPacketTypes`/`supportedPacketTypes`):

- `kdeconnect.audiostream` - `capabilities`, `answer`, `stats`
- `kdeconnect.audiostream.request` - `offer`, `update`, `bye`

A type missing from the supported list means packets are dropped before the plugin sees them, with
no log line on either side. **When a peer does not react at all, check this first.** Dispatch is on
`event` alone; the split exists for the capability handshake, not for routing. Unknown events are
ignored, never errors.

### capabilities

```json
{"event": "capabilities", "protocol": 1, "codecs": ["opus"], "directions": ["send", "receive"],
 "transports": ["dtls-udp", "tls-tcp"], "sampleRates": [48000], "maxChannels": 2, "role": "desktop"}
```

- Sent unsolicited on connect by both sides. Its presence **is** the feature handshake.
- **Echo it exactly once on receipt.** The unsolicited one can arrive before the peer has registered
  a plugin for the type, and an unclaimed packet is dropped with no error and no retry - the feature
  is then absent on one side of a healthy link. Echoing heals it; echoing twice loops forever.
- A peer counts as capable when `protocol > 0` and `codecs` and `directions` are both non-empty.
- `sampleRates` **must** contain 48000. Nothing else is offered or accepted; it is not a negotiation.
- `directions` is from the sender's view: `send` = can originate, `receive` = can play. A user's
  choice not to be sent audio is expressed by dropping `receive`, so the peer never offers.
- `opus` is the only codec. `l16` is reserved and unimplemented; do not offer it. (It was called
  `pcm_s16le` until it became clear RTP L16 is big-endian, so the name promised the wrong order.)
- `protocol` is this document's version, independent of `protocolVersion` 8.

### offer

```json
{"event": "offer", "sessionId": "c1f0e3a4-...", "direction": "to-peer", "codec": "opus",
 "sampleRate": 48000, "channels": 2, "frameMs": 10, "transport": "dtls-udp", "port": 8828,
 "certFingerprint": "sha256:3A:7B:...", "latencyProfile": "low", "fec": true,
 "maxBitrate": 192000, "streamName": "Firefox"}
```

| Field | Rule |
|---|---|
| `direction` | `to-peer` (offerer sends) or `from-peer`. From the **offerer's** view. Unrecognised is refused, never defaulted |
| `port` | where the offerer **already listens**. It listens before offering, so no race. `0` = no media socket: negotiation completes, devices are created, nothing crosses the network |
| `frameMs` | closed set **5, 10, 20, 40, 60**. Checked before it sizes anything - it is a sample count in disguise and the receiver allocates from it |
| `channels` | 1 or 2 |
| `certFingerprint` | `sha256:` + uppercase colon-separated hex. Generate strictly, compare leniently (case folded, prefix and colons stripped). The receiver **must** compare against the pinned certificate and abort on mismatch |
| `latencyProfile`, `maxBitrate` | clamped, not refused |
| `streamName` | UI hint only |

At most **two sessions** per device pair, one per direction; a third is refused `busy`. An offer
unanswered for **10 seconds** is abandoned with a `bye`, or one lost answer holds a direction until
the link drops.

### answer

```json
{"event": "answer", "sessionId": "...", "accepted": true, "codec": "opus", "sampleRate": 48000,
 "channels": 2, "frameMs": 10, "transport": "dtls-udp", "port": 8829,
 "certFingerprint": "sha256:9E:04:...", "reason": ""}
```

The answerer narrows, never widens. Refusal reasons are a closed and therefore coarse set:
`unsupported-codec` (any unsatisfiable media parameter), `no-transport`, `busy`, `denied`,
`no-audio-device`. After `no-transport` the offerer may re-offer **once** with `tls-tcp` and a fresh
`sessionId`, then gives up.

`port` in an answer is not a second place to connect to - the answerer always reaches out. On
`dtls-udp` it is the source port, which the offerer may filter on; on `tls-tcp` it is `0`.

### update

```json
{"event": "update", "sessionId": "...", "volume": 0.6, "muted": false, "maxBitrate": 96000, "latencyProfile": "balanced"}
```

All fields optional. `volume` is a linear 0.0-1.0 gain applied by the **receiver** before playback -
a per-stream gain, not the system volume, so it does not fight `systemvolume`. `maxBitrate` is a
ceiling the rate control never climbs above again. `latencyProfile` retargets the receiver's jitter
buffer only; it does **not** move `frameMs`, which is the wire format and was fixed by the offer. A
receiver that cannot hold the new target keeps the largest it sized its buffer for.

### stats

```json
{"event": "stats", "sessionId": "...", "packetsReceived": 19834, "packetsLost": 12, "packetsLate": 3,
 "jitterMs": 4.1, "bufferMs": 38.0, "concealedMs": 120.0, "clockDriftPpm": 27.4}
```

Sent by the receiver about every 2 s. Replaces RTCP; the control channel is already reliable and
low-rate. Every counter is a **session total, never a delta** - idempotent under a lost or duplicated
report. Every field is required, and a receiver reports **0** for what it does not measure; a sender
must never read 0 as an error. Only `packetsReceived` and `packetsLost` drive anything.
`clockDriftPpm` is the **trend term alone**, positive when the sender's clock runs fast.

### Rate control

Loss over the last report drives FEC and bitrate inside the profile's range:

| Loss | Sender |
|---|---|
| < 1% | after five consecutive clean reports, one step up of an eighth of the range |
| 1-5% | hold, inband FEC on |
| >= 5% | multiply by 0.75 at once, floor at the profile minimum |

Down fast, up slowly. A sender starts at the ceiling, not the floor. FEC is a sender cost driven by
the receiver's reported rate, and recovery is a plain `opus_decode(..., decode_fec=1)` on the next
packet, which degrades to concealment on its own when no FEC data is present.

### bye and timeouts

```json
{"event": "bye", "sessionId": "...", "reason": "user-stopped"}
```

Reasons: `user-stopped`, `device-disconnected`, `transport-failed`, `no-audio-device`, `error`. The
media socket closes immediately after.

**Some reasons revoke the offerer's standing wish for the stream and some do not**, which is what
decides whether it re-offers when the link comes back. Terminal: `user-stopped`, `no-audio-device`,
and the refusals `denied` and `unsupported-codec` - the peer is saying do not come back. Everything
else, `device-disconnected` included, is the link being a link and the wish survives it. Send a
terminal reason only when you mean it; an implementation that answers `denied` for a transient
condition will not be asked again.

`device-disconnected` is recoverable on purpose. It travels over the link that is going away, so on a
real drop it does not arrive at all - both ends learn from their own link loss. It is honest only on
deliberate teardown: unpair, plugin disabled, app killed.

**The RTP silence timeout is transport-specific.**

| Transport | Rule |
|---|---|
| `dtls-udp` | a receiver with no RTP and no `bye` for **5 s** tears down. A datagram socket cannot tell a quiet peer from a dead one |
| `tls-tcp` | **must not** apply it. A broken transport is already a socket error on both ends. Set `SO_KEEPALIVE` instead |

Our sender emits RTP only while samples arrive at its sink, so a paused stream is indistinguishable
from a dead one by packet count. The unconditional rule took the session down on every pause and
removed the output device from the sender's mixer seconds later.

## Media plane

**The offerer listens and the answerer reaches out**, on both transports. One rule that holds
everywhere; it does not depend on which way audio flows. On `dtls-udp` the offerer is the DTLS
server, on `tls-tcp` the TLS server.

Sockets bind to the address of the interface the device link is on, never `0.0.0.0`.

### Framing

**RTP (RFC 3550) with Opus payload (RFC 7587)**, so Wireshark decodes it and ffmpeg can be a peer.

- Payload type **96**. `10`/`11` reserved for L16. Any other payload type is dropped.
- Timestamp clock **48000 Hz regardless of the encoder's internal rate**.
- One Opus frame per packet. At `frameMs: 10`, 100 packets/s/direction.
- SSRC random per session, stable for its lifetime. Marker bit on the first packet after silence.
- No header extensions, CSRCs, padding or RTCP - but a receiver must tolerate and skip them, and
  must drop, never repair, a packet whose header does not add up.
- Over TCP, each packet is length-prefixed with a 16-bit big-endian length (**RFC 4571**).

### Security

DTLS 1.2 or better. Both sides present their device certificate and **must** verify the peer's
against the fingerprint pinned at pairing: a mismatch is a hard failure, never a prompt. Verified
twice - the pinned certificate is the only accepted CA, and the resulting certificate is compared
byte for byte.

**No DTLS cookie exchange.** We know the peer's address from the device link before the first
datagram and drop everything else before it reaches the TLS stack, which is what a cookie buys. A
spoofer who wins the race latches the port and the handshake then fails; that is denial of service
either way, and never a way in, because the handshake still has to end at the pinned certificate.

**No SRTP.** DTLS encrypts the datagrams. The media socket carries nothing but RTP, accepts no
control input, and its attack surface is the DTLS stack plus a fixed-size parser.

### Codec parameters

| Profile | Opus mode | frameMs | Bitrate range | Jitter target |
|---|---|---|---|---|
| `low` | `RESTRICTED_LOWDELAY` | 10 | 96-160 kbps | 20 ms |
| `balanced` | `AUDIO` | 20 | 128-192 kbps | 60 ms |
| `stable` | `AUDIO` | 20 | 96-160 kbps | 200 ms |

Top of the range is the `maxBitrate` a fresh offer carries; the bottom is where a lossy link parks.
DTX stays **off** - it saves bandwidth we do not need and complicates the receiver clock.

`low` budget, desktop to phone on a quiet 5 GHz LAN: 10 ms capture quantum + 3 ms encode + 1-5 ms
network + 20 ms jitter buffer + 15 ms decode and playback = **~45-50 ms**. `balanced` ~120 ms,
`stable` ~250 ms. The playback buffer holds one and a half quanta; the jitter target belongs to the
jitter buffer and is not counted twice.

### Clock drift

Clocks differ by tens of ppm; at 50 ppm the buffer moves 180 ms per hour, which is why a naive
implementation sounds perfect for ten minutes.

- **Pace the sender off its audio clock, not the wall clock.** A timer-paced sender has a real rate
  difference and pins the receiver's compensator at its bound. Measured with `ffmpeg -re`: +200 ppm,
  permanently, with no headroom left.
- The receiver corrects on the **trend** of a long (30 s) average of buffer fill - the trend is the
  clock difference. Correcting on the level alone leaves a standing offset and oscillates.
- Bound to +/- 200 ppm, slewed, **never stepped**.
- **How the correction is applied is the receiver's business.** Continuous resampling where the
  platform allows it (the desktop uses soxr); where it does not, an occasional resync that drops the
  accumulated excess in one step. Android forced the second: its pitch-preserving stretch warbles at
  20 ppm, and a low-latency `AudioTrack` refuses playback-rate changes outright, so continuous
  correction costs the fast path. About one skip every 90 minutes at 20 ppm, preferred by ear over
  permanent artefacts.
- Stop feeding the estimator whenever the consumer stalls, or a stall reads as clock difference and
  pegs the correction at its bound.

## Non-goals for v1

Video or A/V sync. Multi-device fan-out (not forbidden, not attempted). Internet or relay operation;
LAN only. Replacing `systemvolume` or `mpriscontrol` - this moves samples, they own volume and
transport control.
