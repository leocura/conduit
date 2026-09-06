# audiostream measurements

Numbers with the conditions they were taken under. A number without its conditions is not a
measurement, so every section below says what the machine was doing at the time and what the figure
does *not* cover.

These are the regression baseline.

## The machine

One host, `Linux 7.0.10 cachyos-rt-bore`, PipeWire 1.6.6, `pipewire-pulse`, no PulseAudio daemon.
Two build-tree `conduitd` instances on separate D-Bus session buses and separate config
directories, paired with each other, talking over the LAN interface (192.168.15.6) rather than
loopback. Opus 160 kbps, 48 kHz stereo, `dtls-udp`, unless a row says otherwise.

The degradation matrix below uses a different link: a **veth pair between two network namespaces**,
which is what makes `tc netem` available without root. See CLAUDE.md for the recipe. Everything else
about the two daemons is the same, and the 0% row is there to show that the link itself did not
change the answer.

**What one host cannot show.** Both daemons take their sample clock from the same PipeWire graph, so
the two ends of the link do not actually disagree about what a second is. The soak below therefore
proves that the drift loop is stable and does not wind up on its own; it cannot prove that the loop
*corrects* a real crystal difference. That case is covered synthetically in "Drift convergence", and
closed for real - on the phone's side of the link rather than this one - in "Against the Android
client", where two genuinely different clocks disagree by about 23 ppm.

## End-to-end latency

Measured by a two-channel probe: one `pw-record` node started unlinked (`--target 0`), with the
sending virtual sink's `monitor_FL` wired to one input port and the receiving virtual source's
`capture_FL` to the other. Both channels are then aligned by the graph itself, so the answer does
not depend on when any process started. Four 10 ms bursts of 1 kHz are played into the sink; the
latency is the lag of the peak in the cross-correlation of the two channels' level envelopes,
resolved to 0.5 ms.

| Profile | frameMs | Jitter target | Measured | PROTOCOL.md budget | Correlation |
|---|---|---|---|---|---|
| `low` | 10 | 20 ms | **47.0 ms** | ~45-50 ms | 0.994 |
| `balanced` | 20 | 60 ms | **111.5 ms** | ~120 ms | 1.000 |
| `stable` | 20 | 200 ms | **251.5 ms** | ~250 ms | 1.000 |

All three are inside budget. The figure is sink-to-source: it includes the capture quantum, the
encoder, the network, the jitter buffer and the playback ring, and excludes whatever buffering the
application feeding the sink and the application reading the source add on their own.

**Rejected: a loopback through the link.** Linking the receiving source back into the sending sink
and timing the echoes looks like the obvious method and does not work. Opus at these bitrates is
near transparent, so the loop gain is about 1: instead of a decaying echo train there is a sustained
tone with no period in it. The first attempt appeared to measure 31 ms, which was exactly the
onset-detector's hold-off and nothing else.

## Four hour soak

`low` profile, one `to-peer` session, a continuous two-tone signal into the sending sink and a
continuous consumer on the receiving source. The receiver's `stats` sampled every 30 s.

Duration **14373 s (3 h 59 min)**, 478 samples.

| | |
|---|---|
| Packets received | 1440239 |
| Lost / late / duplicated | **0 / 0 / 0** |
| Concealed | **0 ms** |
| Overruns (frames dropped because nothing was consuming) | **0** |
| Underruns after the buffer reached its working level | **0** |
| Underruns in the first 30 s | 9 |
| `clockDriftPpm`, whole run | mean **-0.46**, median -0.36 |
| `clockDriftPpm`, after the first hour | mean 0.17, range -52.7 to +53.2 |
| `bufferMs`, after the first hour | mean 39.8, range 27.7 to 50.0 |
| `jitterMs` | mean 1.49, max 3.29 |

Three 12 s recordings taken from the receiving source at t=60 s, t=7200 s and t=14310 s: 119 windows
of 100 ms each, **0 below -34 dBFS**, peak window -11 dBFS. The stream was still carrying real audio
at the end, not silence from a session that had quietly stopped.

**Reading the drift figure.** The mean is zero, which is the right answer for two daemons sharing one
sample clock. The instantaneous value wanders within about +/- 53 ppm because that is the loop doing
its job - holding the buffer against scheduling noise - not a clock difference being tracked. What
matters is that the wander is bounded and that the buffer it controls stayed between 27.7 and
50.0 ms for four hours without a single underrun. An earlier version of the controller, which
corrected on the buffer *level* rather than its trend, instead limit-cycled at +/- 30 ppm with a
20 minute period and produced underruns in bursts; that is why the shipped one follows the trend.

**The nine underruns.** All of them fall in the first 30 seconds, while the playback ring fills from
the 15 ms it is primed with to the ~40 ms the link settles at. They are not drift-induced - the
criterion this phase is measured against - and none occurred in the remaining 3 h 59 min. The
engine's counters are reset when the first RTP packet arrives, so these are underruns of the running
stream and not leftovers from the media handshake.

## Drift convergence

Two independent crystals cannot be produced on one host, so the loop is closed synthetically in
`audiostreamcodectest`: the buffer is fed at a sender's rate, drained at ours, and the ratio the
compensator asks for decides how much of the feed survives. Equilibrium exists only where the ratio
equals the mismatch.

| Simulated mismatch | Settles at | Worst buffer excursion |
|---|---|---|
| +60 ppm | +60.0 ppm | 10 ms |
| -45 ppm | -45.0 ppm | 10 ms |

Two hours of 10 ms frames per case, in under a second of test time.

## Degradation matrix

`low` profile, `dtls-udp`, one `to-peer` session over the veth link. Loss is `netem` on the sending
namespace's egress, **filtered to UDP** so the TLS control socket does not take it too - a 15% run
that also broke the control plane would be measuring TCP, not the media path. Two minutes per row
(30 s for the 0% row), a continuous four-tone hop into the sending sink, a continuous `pw-record` on
the receiving source. Counters are the receiver's last `stats`; the audio column counts 100 ms
windows below -34 dBFS in the recording, which is the same criterion Phase 3 used.

| netem loss | Reported loss | Late | Concealed | Buffer (mean/max) | Bitrate | Dropout windows |
|---|---|---|---|---|---|---|
| 0% | 0.00% | 0 | 0 ms | 31.5 / 31.7 ms | 160k held | **0** of 279 |
| 1% | 0.88% | 0 | 1060 ms | 42.4 / 44.6 ms | 160k held | **0** of 1179 |
| 5% | 4.99% | 0 | 6030 ms | 48.5 / 58.0 ms | 160k -> 96k | **0** of 1179 |
| 15% | 15.21% | 0 | 18360 ms | 64.4 / 77.0 ms | 160k -> 96k | **0** of 1179 |

Reading it:

- **Nothing is heard as a dropout, up to 15%.** Concealed time tracks the loss exactly (5% of 120 s
  is 6.0 s), which is what it should: every missing frame is concealed or recovered from the next
  packet's FEC, and none of them lands as silence. The criterion is coarse - it says the audio never
  stops, not that it never degrades - and at 15% the concealment is audible as roughness.
- **Late is zero everywhere.** `netem loss` drops, it does not reorder, so this matrix says nothing
  about reordering; the codec test is what covers that.
- **The rate control does what the table in PROTOCOL.md says.** It holds at 1%, which is the "hold"
  band, and walks to the floor at 5% and above. At exactly 5% the per-report rate straddles the
  threshold, and the controller still ends at the floor: a report at or above 5% costs a step down
  that five clean reports have to pay back, so the asymmetry decides a coin flip downward. That is
  the intended bias.
- **The buffer grows with loss even though the jitter does not.** Measured jitter stays around 1 ms
  in every row; the growth is `bufferMs` counting the span the jitter buffer holds, which widens
  when the packets that would have retired the play head never arrive. It is not the adaptive target
  reacting, and it is not a leak - it settles.

## Interface change

The same link, 0% loss, with `ip link set veth-a down` for 3 seconds at t=10.

| | |
|---|---|
| Audio lost | one gap, **3.0 s**, matching the outage exactly |
| Recovery | automatic, no re-offer, no `bye` from either end |
| Underruns during the outage | 583, all inside those 3 seconds |
| Reported loss / late after recovery | 0 / 0 |

The session survives because 3 seconds is inside the 5 second receive timeout. The underruns are the
playback ring draining with nothing arriving to refill it, which is what an outage is; the receiver
re-primes and the jitter buffer starts a new stream when the sequence number jumps further than it
can hold. Taking the interface down also removes the address the media socket is bound to, and the
socket survives that - which is the part that could have wedged and did not.

## Session churn and leaked nodes

Same link, `start`/`stop` over D-Bus with 0.4 s per cycle.

| | |
|---|---|
| Sessions offered and negotiated | **101**, none refused |
| PipeWire nodes named `conduit_*` after the cycles | **0** |
| Nodes while one session runs | 2, the sender's sink and the receiver's source |
| Nodes after `SIGKILL` of both daemons mid-session | **0** |

The `SIGKILL` result is the one that matters and it is structural rather than lucky: the node belongs
to the client connection, so the server drops it when the process dies. Nothing is loaded into the
server that could outlive it.

## Other degradation

| Case | How it was produced | Result |
|---|---|---|
| Graph sample rate changed under a running session | `pw-metadata -n settings 0 clock.force-rate 44100`, then back, over a session carrying audio | 3510 packets, **0 lost, 0 late, 0 concealed**, session never dropped. `clockDriftPpm` wandered to -115 while the graph rate moved, inside its +/- 200 bound |
| Audio node removed under us | `pw-cli destroy` on the receiver's virtual source | the engine reported the node lost, the receiver tore the session down with `no-audio-device`, and the sender logged `peer ended session ... no-audio-device`. No node left behind |
| Peer process killed | `SIGKILL` on the far daemon | link drops, plugins unload, session and node gone with them; no `bye` is sent because there is nothing left to send it on |

A real audio device being unplugged is **not** in this table and cannot be: the node a session
creates is virtual and is not backed by hardware, so no unplug can remove it. What can remove it is
the sound server going away, and that is the row above.

## Interoperability

`plugins/audiostream/interop/thirdparty-peer.py`, a second implementation written from PROTOCOL.md,
against one build-tree daemon over the same veth link. The peer pairs as an ordinary Conduit
device and hands the media to `ffmpeg`, which does the RTP depayloading and the Opus coding with no
help from our code. Transport `tls-tcp`, `low` profile, 40 s per direction.

| Direction | Result |
|---|---|
| Desktop sends, ffmpeg plays | 4045 packets, 0 lost, 0 late. ffmpeg wrote 40.45 s of 48 kHz stereo from an SDP alone; 0 of 384 windows below -34 dBFS, and the four-tone hop came out as 440 / 660 / 880 / 1100 Hz in order |
| ffmpeg sends, desktop plays | 4048 packets sent, **4032 received, 0 lost, 0 late, 0 concealed**; 40.1 s recorded off our virtual source, 0 of 370 windows silent, dominant tone 440 Hz as sent |
| Payload types seen by the third party | `96` only, marker bit on exactly one packet - the first |
| DTLS against OpenSSL rather than Qt | `openssl s_client -dtls1_2` with the paired certificate: handshake completes, `ECDHE-ECDSA-AES256-GCM-SHA384`, `Verify return code: 0 (ok)` in both directions |
| DTLS with a certificate that was never paired | handshake never completes, 0 bytes read, no cipher; our end times the unanswered offer out and tears down |

**The drift compensator saturates against ffmpeg.** In the direction where ffmpeg sends,
`clockDriftPpm` sits at its +200 ppm bound and the buffer swings between 38 and 59 ms, against
roughly zero and 27-50 ms for our own sender. That is ffmpeg being a poor clock, not a defect:
`-re` paces off the wall clock, which is not the same thing as an audio clock, so there really is a
rate difference and the loop really is correcting it as hard as it is allowed to. It cost nothing -
no loss, no concealment, no underrun after startup - but a client that paces its sender off anything
other than its audio clock will look like this, and that is worth knowing before someone spends a
day on it in Kotlin.

`jitterMs` was 10.5 from ffmpeg against 1-3 from our own sender, for the same reason.

## Against the Android client

The phone half, from `~/Development/audiostream-android/kdeconnect-android` on branch `audiostream`.
A POCO X6 5G on Android 13 over ordinary Wi-Fi, `tls-tcp`, `low` profile, desktop sending. These are
the client's numbers, read off the desktop's `stats` and the phone's log; the detail behind them is
in that tree's `CLAUDE.md`, and none of it is reproducible from this repository alone.

| | |
|---|---|
| Longest clean run | **35 minutes, 213230 packets, 0 lost** |
| Steady state | jitter 2-3 ms, buffer 20-30 ms against a 20 ms target, one `AudioTrack` underrun at startup |
| Packet rate | 100/s, which is `frameMs: 10` arriving intact |
| `clockDriftPpm` | **~23 ppm, steady** |
| How that run ended | control link dropped, plugin unloaded, `bye` with `device-disconnected`; nothing restarted it |

**This is the first drift figure in this document taken across two real clocks.** Everything above
was two daemons sharing one PipeWire graph, which is why the soak could only prove the loop does not
wind up. A desktop and a phone genuinely disagree about what a second is, by about 23 ppm here, and
the loop tracks it - the case the four hour soak explicitly could not close. It is one link and one
pair of devices, so it is an existence proof rather than a distribution.

**The screen-off behaviour is measured only by accident, and it is the interesting part.** The run
above was not a deliberate soak. In the seconds before the link died the desktop was reporting
`jitter 393 ms buffer 180 ms`: the RFC 3550 estimate up by two orders of magnitude and the phone's
buffer grown to absorb it, which is Wi-Fi power save doing exactly what ANDROID_GUIDELINES predicts.
Nothing was lost at any point - the stream stayed intact and the latency the feature exists for was
gone. A `WifiLock` was held throughout, so it is not sufficient on its own.

Not measured against the phone, and not to be inferred from the desktop-to-desktop rows: end-to-end
latency, anything under packet loss, and `dtls-udp`, which the client does not implement.

## Codec

`audiostreamcodectest`, no audio device and no network, 1.0 s total.

| | |
|---|---|
| Median segmental SNR through 5% loss, reorder up to 3, duplication | **41.7 dB** (threshold 25 dB) |
| Encoder delay, recovered by search rather than hardcoded | 120 frames (2.5 ms) |
| Median segmental SNR through the drift resampler at ratio 1 | **76.4 dB** |
| Resampler delay at ratio 1 | 0 frames |

The resampler figures are why `SOXR_QQ` is enough: at a correction bounded to 200 ppm there is
nothing a longer filter would resolve, and a longer filter's delay would come straight out of the
`low` budget.
