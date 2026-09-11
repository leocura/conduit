# Roadmap

Status of both halves, in one place. Split across two trees this drifted every time.

**v1 is:** desktop -> phone audio someone would choose over SoundWire. Routable per app,
authenticated by pairing they already did, under 50 ms on `low`, stable for hours. The reverse
direction works and is not an afterthought, but it is the second thing fixed when both are broken.

**Where this is going,** so that v1 is not mistaken for the destination: the phone as a companion
surface for the desktop - the Dreamcast VMU, the Wii U GamePad, the Touch Bar - showing and
controlling what the desktop is doing, eventually for selected games and apps. `audiostream` is the
first surface of that kind and the proving ground for the machinery the rest needs.

Two things follow, and they are the reason this paragraph exists. The **control plane is not
audio-shaped**: capabilities, offer/answer/update/bye, direction and transport negotiation are
generic session negotiation that happens to carry Opus today, and every choice frozen there binds
whatever comes next. And the **inherited plugins are substrate** - the payload channel, pairing and
the device model, clipboard, input, mpris - so a bug in them is on the path, not off it.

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
| 5 | **Recover automatically after a link drop** | **Done.** Verified on a POCO X6 with its Wi-Fi switched off; see [PHASE_B.md](PHASE_B.md) |
| 6 | Send path (`AudioPlaybackCapture` or mic) | Not started |

Milestone 5 preceded the send path deliberately: a phone on Wi-Fi drops, so a stream that does not
come back by itself is not usable.

The client also has a UI now, which is not a numbered milestone because it was never one: until it
existed a stream started, played and ended with nothing on the phone to say so and no way to stop it.
A plugin button opens a session screen (live stats with what each number means, volume, mute, stop),
and an ongoing notification carries the same summary and a Stop action while audio plays. Built and
building, **never run on the device** - the screen-off soak and a look at the notification under
Android 13 are still owed.

## Work in flight

[PHASE_A.md](PHASE_A.md) was four independent patches on paths every surface stands on: the
per-device TLS context, upload jobs that never complete, RTP sequence accounting, and the album-art
cache. **Done.**

[PHASE_B.md](PHASE_B.md) moved session lifetime below the plugin. **Done and verified on hardware**,
including the two defects that only a real link drop exposed.

## What v1 still needs

- **A sink that outlives its session.** Half of this is now done and it is worth being precise about
  which half. The node survives a *drop*, because a recoverable teardown parks it and the resuming
  session adopts it - that is what keeps applications attached across a blip. It still does not exist
  before a session starts, so it cannot be selected first and used as a headphone. Needs the node
  created when the peer advertises `capabilities`, and a session started when audio is routed to it.
- **The screen-off soak**, still never run, on either half.

Also open: the `low` budget has only ever been measured desktop to desktop; and whether a
background-arriving offer can take a `mediaPlayback` foreground service type, which the Android 13
test phone cannot answer because the types are only enforced from 14.

## Decisions not to relitigate

| Decision | Because |
|---|---|
| Media does not use the payload channel | it closes on a drained input and is TCP. See PROTOCOL.md |
| Offerer listens, answerer connects, both transports | one rule beats two that each look right alone |
| No `codec/jitterbuffer` until Phase 4 | the Phase 3 version would have been one integer, thrown away |
| Jitter buffer holds encoded packets | an Opus decoder carries state, so late reinsertion is only possible before decode |
| Drift on the trend, not the level | level-following leaves a standing offset and limit-cycles (+/- 30 ppm, 20 min period) |
| No DTLS cookie exchange | the link already told us the peer's address |
| Recovery is driven by intent, not by `autoStart` | a config flag cannot tell a dropped link from a user pressing Stop, and resurrected a stream after a deliberate stop |
| The resume window opens on media failure, not plugin teardown | the control link reported a device reachable for over a minute after its media socket had died |
| A recoverable teardown parks the audio node | destroying it hands the user's output device away and PipeWire scatters their applications onto a sink nobody is listening to |
| `PulseEngine` deferred | `libpulse-simple` cannot create a virtual device, and no machine here runs PulseAudio |
| Android resyncs instead of retiming | the stretcher warbles and a fast track refuses rate changes |
| One repo, both halves | the scope and spec drifted across two, repeatedly |
| KDE upstream sync given up | the cost of that merge, paid once, against drift paid forever |
| Inherited plugins are finished, not tolerated | the companion surface stands on them, and none of it can go upstream anyway |
| Session lifetime belongs below the plugin | screen-off, Doze and reconnect are every surface's problem, not `audiostream`'s |
