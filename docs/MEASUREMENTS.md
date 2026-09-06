# Measurements

Numbers with the conditions they were taken under. A number without its conditions is not a
measurement. These are the regression baseline.

## Rigs

| Rig | What |
|---|---|
| **A** | one host, PipeWire 1.6.6, two daemons on separate session buses and config dirs, over the LAN interface (not loopback). Opus 160 kbps, 48 kHz stereo, `dtls-udp` unless stated |
| **B** | rig A over a **veth pair between two network namespaces**, which is what makes `tc netem` available without root |
| **C** | one daemon against the phone: POCO X6 5G, Android 13, ordinary Wi-Fi, `tls-tcp`, `low`, desktop sending |

**Both daemons in A and B share one sample clock**, so those runs prove the drift loop is stable and
does not wind up; they cannot prove it corrects a real crystal difference. Rig C closes that.

## Latency (rig A)

Two-channel probe: one `pw-record` started unlinked (`--target 0`), the sending sink's `monitor_FL`
wired to one input port and the receiving source's `capture_FL` to the other, so the graph aligns
them and the answer does not depend on when a process started. Four 10 ms bursts of 1 kHz; latency
is the cross-correlation peak of the level envelopes, to 0.5 ms.

| Profile | frameMs | Jitter target | Measured | Budget |
|---|---|---|---|---|
| `low` | 10 | 20 ms | **47.0 ms** | ~45-50 ms |
| `balanced` | 20 | 60 ms | **111.5 ms** | ~120 ms |
| `stable` | 20 | 200 ms | **251.5 ms** | ~250 ms |

Sink to source: includes capture quantum, encoder, network, jitter buffer, playback ring. Excludes
whatever the feeding and reading applications add.

**Rejected: looping the receiver back into the sender.** Opus is near transparent at these rates, so
loop gain is ~1 and it sustains into a tone with no period. The first attempt "measured" 31 ms,
which was the onset detector's hold-off.

## Four hour soak (rig A, `low`, one `to-peer`)

**14373 s, 1440239 packets.**

| | |
|---|---|
| Lost / late / duplicated | **0 / 0 / 0** |
| Concealed | **0 ms** |
| Underruns after the buffer reached working level | **0** (9 in the first 30 s, while the ring fills) |
| `clockDriftPpm` | mean **-0.46**; after the first hour, range -52.7 to +53.2 |
| `bufferMs` after the first hour | mean 39.8, range 27.7 to 50.0 |
| `jitterMs` | mean 1.49, max 3.29 |

Three 12 s recordings at t=60, 7200 and 14310 s: 0 of 119 windows below -34 dBFS. Still carrying
audio at the end, not silence from a session that had quietly stopped. The +/- 53 ppm wander is the
loop holding the buffer against scheduling noise, not a clock difference.

## Against the phone (rig C)

| | |
|---|---|
| Longest clean run | **35 minutes, 213230 packets, 0 lost** |
| Steady state | jitter 2-3 ms, buffer 20-30 ms against a 20 ms target, one `AudioTrack` underrun at startup |
| `clockDriftPpm` | **~23 ppm, steady** |
| How it ended | control link dropped, plugin unloaded, `bye` with `device-disconnected`, nothing restarted it |

**The only drift figure here from two real clocks.** One link and one pair of devices, so it is an
existence proof, not a distribution.

**Screen-off is measured only by accident, and it is the interesting part.** In the seconds before
that link died the desktop reported `jitter 393 ms buffer 180 ms` - the RFC 3550 estimate up two
orders of magnitude, the phone's buffer grown to absorb it, nothing lost, and the latency the
feature exists for gone. A `WifiLock` was held throughout, so **it is not sufficient on its own**.

Not measured against the phone: end-to-end latency, behaviour under loss, and `dtls-udp`, which the
client does not implement.

## Degradation (rig B, `low`, `dtls-udp`)

`netem` on the sending namespace's egress, **filtered to UDP** so the TLS control socket does not
take it too. Two minutes per row. Audio column counts 100 ms windows below -34 dBFS.

| netem loss | Reported | Late | Concealed | Buffer mean/max | Bitrate | Dropouts |
|---|---|---|---|---|---|---|
| 0% | 0.00% | 0 | 0 ms | 31.5 / 31.7 ms | 160k held | **0** of 279 |
| 1% | 0.88% | 0 | 1060 ms | 42.4 / 44.6 ms | 160k held | **0** of 1179 |
| 5% | 4.99% | 0 | 6030 ms | 48.5 / 58.0 ms | 160k -> 96k | **0** of 1179 |
| 15% | 15.21% | 0 | 18360 ms | 64.4 / 77.0 ms | 160k -> 96k | **0** of 1179 |

- Nothing is heard as a dropout up to 15%. Concealed time tracks loss exactly; at 15% the
  concealment is audible as roughness. The criterion says the audio never stops, not that it never
  degrades.
- **Late is zero everywhere because `netem loss` drops, it does not reorder.** This says nothing
  about reordering; the codec test covers that.
- The buffer grows with loss although jitter stays ~1 ms: `bufferMs` counts the span the jitter
  buffer holds, which widens when the packets that would retire the play head never arrive.

## Interface change, churn, other (rig B)

| Case | Produced by | Result |
|---|---|---|
| 3 s outage | `ip link set veth-a down` | one **3.0 s** gap, automatic recovery, no `bye`, 583 underruns all inside it, 0 lost after. Survives because 3 s is inside the 5 s receive timeout |
| 8 s outage | same | receiver timed out at 5 s, both ends tore down cleanly |
| 101 start/stop cycles | D-Bus, 0.4 s each | none refused, **0** leaked `conduit_*` nodes |
| `SIGKILL` both daemons mid-session | | **0** nodes left. Structural: the node belongs to the client connection |
| Graph sample rate changed under a session | `pw-metadata ... clock.force-rate 44100` | 3510 packets, 0 lost/late/concealed, drift wandered to -115 ppm inside its bound |
| Audio node destroyed under us | `pw-cli destroy` | engine reported it, receiver tore down `no-audio-device`, no node left |
| Peer killed | `SIGKILL` far daemon | link drops, plugins unload, session and node go with them, no `bye` possible |

A real device unplug is **not** here and cannot be: the node is virtual and backed by no hardware.
What can remove it is the sound server going away, which is the row above.

## Interop (rig B, `tls-tcp`, `low`, 40 s per direction)

`thirdparty-peer.py`, written from PROTOCOL.md, handing media to `ffmpeg`.

| Direction | Result |
|---|---|
| Desktop sends, ffmpeg plays | 4045 packets, 0 lost, 0 late; 40.45 s written from an SDP alone, 0 of 384 windows silent, four-tone hop in order |
| ffmpeg sends, desktop plays | 4048 sent, 4032 received, **0 lost, 0 late, 0 concealed**, dominant tone as sent |
| Payload types seen | `96` only, marker on exactly one packet, the first |
| DTLS against OpenSSL | `openssl s_client -dtls1_2` with the paired certificate: handshake completes both directions |
| DTLS with an unpaired certificate | never completes, 0 bytes, our end times out and tears down |

**The drift compensator saturates against ffmpeg**: +200 ppm, buffer 38-59 ms, because `-re` paces
off the wall clock. It cost nothing measurable, and it leaves no headroom.

## Codec (`audiostreamcodectest`, no device, no network, 1.0 s)

| | |
|---|---|
| Median segmental SNR through 5% loss, reorder 3, duplication | **41.7 dB** (threshold 25) |
| Encoder delay, recovered by search not hardcoded | 120 frames (2.5 ms) |
| Median segmental SNR through the drift resampler at ratio 1 | **76.4 dB**, 0 frames delay |
| Drift loop closed synthetically | settles at +60.0 / -45.0 ppm for a +60 / -45 ppm mismatch, 10 ms worst excursion |

The resampler figures are why `SOXR_QQ` is enough: bounded to 200 ppm there is nothing a longer
filter would resolve, and its delay would come out of the `low` budget.
