# Phase A - the paths everything stands on

Four independent patches. None blocks another; any order, any split across agents. Each is small,
each has a real test, and each sits on a path a companion surface will depend on (see
[ROADMAP.md](ROADMAP.md) for why that is the sorting criterion).

Read [CLAUDE.md](../CLAUDE.md) first. The hard rules there are compile errors with bad messages, and
the build traps cost hours if rediscovered. **Do not commit unless asked.**

| Build | Command |
|---|---|
| Desktop | `cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug -DBUILD_TESTING=ON && cmake --build build -j 4` |
| Desktop tests | `ctest --test-dir build --output-on-failure -E notificationstest` |
| Android | `./gradlew assembleDebug && ./gradlew testDebugUnitTest` (from `android/`) |

`-j 4` is not tuning; default Ninja parallelism OOMs the machine. `notificationstest` hangs on a bare
session and is excluded deliberately.

---

## A1 - Cache the per-device SSL context (Android)

**Problem.** [`SslHelper.getSslContextForDevice()`](../android/src/main/java/org/kde/kdeconnect/helpers/security/SslHelper.kt:142)
rebuilds a `KeyStore`, a `KeyManagerFactory`, a `TrustManagerFactory` and an `SSLContext` on every
call. Its own TODO at `:143` records that it is called once per payload sent. Sole caller is `:192`.

Under a companion surface pushing frequent small payloads this is the cost of the channel, not a
curiosity.

**Do.** Cache the `SSLContext` keyed by `(deviceId, isDeviceTrusted, local certificate generation)`.
Return the immutable context; construct once, off the UI thread.

**The key must include trust state.** Trusted and untrusted contexts differ in their trust managers -
the untrusted path uses `trustAllCerts`. A cache keyed on `deviceId` alone can hand a
`trustAllCerts` context to a device that has since been paired, silently removing certificate
pinning. That is the one way this patch can do harm; everything else is a performance question.

**Invalidate on** pairing, unpairing, and certificate regeneration. An in-memory cache gets process
restart for free. Pair and unpair both pass through `Device.kt` (`:216` and `:236`); find the
certificate regeneration site rather than assuming one.

**Keep** `TLSv1.2`. The comment at `:166` records that 1.3 breaks some older devices; that is a
decision, not an oversight.

**Test** (JVM): same key returns the same instance; differing trust state returns different
instances; unpair evicts; concurrent callers get one construction, not several.

**Done when** repeated sends over an established pairing build zero additional keystores, and
pinning behaviour is unchanged for both trusted and untrusted peers.

---

## A2 - Never leave a failed upload permanently running (desktop)

**Problem.** In [`UploadJob::start()`](../desktop/core/backends/lan/uploadjob.cpp:30), failure to open
the payload (`:43`) and a missing socket (`:48`) each log and `return`. No `emitResult()` runs, so
the `KJob` never completes and callers wait forever. The successful paths at `:90` and `:95` do call
`emitResult()`, so the contract exists and these two branches simply escape it.
[`BluetoothUploadJob`](../desktop/core/backends/bluetooth/bluetoothuploadjob.cpp:35) has the same
early return, with a TODO admitting the missing cleanup.

**Do.** Give each failure a specific `KJob` error code and a useful `errorText`, release owned input
and socket state, and complete the job.

**Queue the completion.** `KJob` callers may connect to `result` after `start()` returns, so emitting
synchronously from `start()` loses the signal. Defer it - a queued invocation or a zero-timer - and
keep the asynchronous contract the successful paths already honour.

**Test** (ctest): unreadable input, missing socket, and mid-transfer write failure each produce
**exactly one** terminal completion, carry a distinguishable error, and leave no open descriptor.
Assert one completion, not "at least one" - a double `emitResult()` is the other way to break this.

**Done when** every terminal error reaches the caller and no transfer can sit in a running state
after its I/O has failed.

---

## A3 - Correct RTP sequence accounting (Android)

**Problem.** [`MediaReceiver`](../android/src/main/java/org/kde/kdeconnect/plugins/audiostream/MediaReceiver.kt:184)
detects sequence wrap with `packet.sequence < maxSequence - REORDER_WINDOW` (`REORDER_WINDOW` is 1000,
`:223`), then bumps the cycle counter and resets `maxSequence`. A sufficiently old reordered packet
near a wrap is misclassified as a wrap, which corrupts the extended sequence number and therefore the
expected/lost counts. Duplicates are counted as receptions.

**This is not a cosmetic stats bug.** [PROTOCOL.md](PROTOCOL.md#rate-control) makes loss over the last
report drive FEC and bitrate, and the desktop reads those counts off the phone at
[`audiostreamplugin.cpp:381`](../desktop/plugins/audiostream/audiostreamplugin.cpp:381). A bogus loss
spike throttles a healthy link. Any latency measured before this patch is measured through a sensor
that may be lying.

**Do.** Implement RFC 3550 `update_seq` properly: a probation phase for a new source, `MAX_DROPOUT`
and `MAX_MISORDER` thresholds, an explicit bad-sequence recovery path, and duplicate detection that
either counts duplicates separately or discards them before they reach `packetsReceived`.

**Test** (JVM, deterministic, no device): normal wrap; a late packet from the previous cycle arriving
after the wrap; duplicates; a burst reorder inside the window; and a restart with a new SSRC. Pure
logic - this needs no phone and no desktop.

`desktop/plugins/audiostream/interop/thirdparty-peer.py` is a second implementation written from the
protocol document and can generate adversarial sequences if a live source is wanted.

**Done when** each of those five cases yields the counts a hand-worked RFC 3550 trace gives, and
duplicates never inflate reception counts.

---

## A4 - Deduplicate and fail album-art fetches (desktop)

**Problem.** Two halves of one defect in the same cache, split across the backlog but not separable.
[`albumart_cache.cpp:64`](../desktop/plugins/mprisremote/albumart_cache.cpp:64) returns `FETCHING`
without recording an in-flight request - its TODO says "First check if we are already fetching it" -
so repeated model lookups each ask the phone for the same art. `:88` has a second TODO for the
missing in-flight validation of responses. And a failed transfer logs and returns without setting a
terminal state, so a consumer such as
[`mprisremoteplayer.cpp:70`](../desktop/plugins/mprisremote/mprisremoteplayer.cpp:70), which branches
on `FETCHING`, can wait forever or refetch a broken URL endlessly.

**Fix both together.** Dedup without a terminal failure state converts a request storm into one
permanently stuck placeholder; a failure state without dedup still storms.

**Do.**
- An in-flight map keyed by remote URL, carrying the requesting players as subscribers.
- Exactly one fetch per URL; fan completion **and** error out to every subscriber.
- A terminal `FAILED` state (see the enum at `albumart_cache.h:51`) with an error and a retry-after
  timestamp, so views replace loading placeholders deterministically.
- Bounded backoff before retry; clear the failure when the remote URL changes.
- Remove the temporary output file on failure.

**Test.** Repeated lookups of one URL across several delegates produce one request and one payload
transfer. A failing URL produces one `FAILED`, notifies every waiter, leaves no temp file, and does
not retry before its backoff expires.

**Done when** opening and repainting an mpris-heavy device page costs one network request per unique
album-art URL, and no cache entry can remain `FETCHING` after its transfer has ended.
