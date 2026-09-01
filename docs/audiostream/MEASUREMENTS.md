# audiostream measurements

Numbers with the conditions they were taken under. A number without its conditions is not a
measurement, so every section below says what the machine was doing at the time and what the figure
does *not* cover.

These are the regression baseline: Phase 6 must not make them worse.

## The machine

One host, `Linux 7.0.10 cachyos-rt-bore`, PipeWire 1.6.6, `pipewire-pulse`, no PulseAudio daemon.
Two build-tree `kdeconnectd` instances on separate D-Bus session buses and separate config
directories, paired with each other, talking over the LAN interface (192.168.15.6) rather than
loopback. Opus 160 kbps, 48 kHz stereo, `dtls-udp`, unless a row says otherwise.

**What one host cannot show.** Both daemons take their sample clock from the same PipeWire graph, so
the two ends of the link do not actually disagree about what a second is. The soak below therefore
proves that the drift loop is stable and does not wind up on its own; it cannot prove that the loop
*corrects* a real crystal difference. That case is covered synthetically instead - see "Drift
convergence" - and honestly needs a second machine to close.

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
| Overruns (ring trimmed because nothing was consuming) | **0** |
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
