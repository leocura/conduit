# Roadmap

Status of both halves, in one place. Split across two trees this drifted every time.

**v1 is:** desktop -> phone audio someone would choose over SoundWire. Routable per app,
authenticated by pairing they already did, under 50 ms on `low`, stable for hours. The reverse
direction works and is not an afterthought, but it is the second thing fixed when both are broken.

## Desktop - all phases done

| # | Phase | Shipped |
|---|---|---|
| 0 | Control plane, session handshake | offer/answer/bye, D-Bus surface, capability handshake |
| 1 | PipeWire engine | one `pw_stream` per session as `media.class` sink or source, lock-free SPSC ring |
| 2 | Codec and framing | Opus, RTP pack/unpack, RFC 4571, allocation-free on the send path |
| 3 | Transport | DTLS over UDP, TLS over TCP fallback with one re-offer, certificate pinning |
| 4 | Jitter buffer and drift | adaptive target, encoded-packet reordering, PLC, FEC, soxr drift correction |
| 5 | User interface | settings, device page per direction, plasmoid action, notifications |
| 6 | Adaptation and hardening | bitrate control, offer/capability healing, wire-value validation |
| 7 | Second implementation | `desktop/plugins/audiostream/interop/thirdparty-peer.py`, written from PROTOCOL.md |

## Phone - through 4 of 6

| # | Milestone | State |
|---|---|---|
| 1 | Control plane only, `port: 0` | **Done** |
| 2 | Media socket, no decoding | **Done.** 5984 packets / 73 s, 0 lost, 0 late, steady 100/s |
| 3 | Decode and play (libopus + `AudioTrack`) | **Done.** Audible, on the low-latency fast path |
| 4 | Jitter buffer, PLC, FEC, drift | **Done** on a quiet link, by ear. Screen-off soak never run |
| 5 | **Recover automatically after a link drop** | **Next.** Half of it is desktop work, below |
| 6 | Send path (`AudioPlaybackCapture` or mic) | Not started |

Milestone 5 precedes the send path deliberately: a phone on Wi-Fi drops, so a stream that does not
come back by itself is not usable.

## What v1 still needs

Both are desktop work, both surfaced by the client, neither started.

- **Re-offer a session that is still wanted.** A dropped control link unloads the plugin, the phone's
  `onDestroy` sends `bye`, the desktop frees the direction, and nothing restarts it. That ended a
  working 35 minute run with a hand-written D-Bus call the only way back. The phone never offers, so
  only the desktop can. A media socket error must still tear the media path down - it just must not
  be terminal for the intent to stream.
- **A sink that outlives its session.** It is in the output device list now, but cannot be selected
  before a session starts and vanishes when one ends, so it is not a headphone. Needs the node
  created when the peer advertises `capabilities`, and a session started when audio is routed to it.

Also open: the `low` budget has only ever been measured desktop to desktop; the screen-off soak; and
whether a background-arriving offer can take a `mediaPlayback` foreground service type, which the
Android 13 test phone cannot answer because the types are only enforced from 14.

## Decisions not to relitigate

| Decision | Because |
|---|---|
| Media does not use the payload channel | it closes on a drained input and is TCP. See PROTOCOL.md |
| Offerer listens, answerer connects, both transports | one rule beats two that each look right alone |
| No `codec/jitterbuffer` until Phase 4 | the Phase 3 version would have been one integer, thrown away |
| Jitter buffer holds encoded packets | an Opus decoder carries state, so late reinsertion is only possible before decode |
| Drift on the trend, not the level | level-following leaves a standing offset and limit-cycles (+/- 30 ppm, 20 min period) |
| No DTLS cookie exchange | the link already told us the peer's address |
| `PulseEngine` deferred | `libpulse-simple` cannot create a virtual device, and no machine here runs PulseAudio |
| Android resyncs instead of retiming | the stretcher warbles and a fast track refuses rate changes |
| One repo, both halves | the scope and spec drifted across two, repeatedly |
| KDE upstream sync given up | the cost of that merge, paid once, against drift paid forever |
