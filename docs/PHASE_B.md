# Phase B - session lifetime below the plugin

Phase B breaks the coupling that ends every long run: **session lifetime is tied to plugin lifetime,
which is tied to control-link liveness, on both ends.** A dropped Wi-Fi link therefore destroys a
session the user still wants, and nothing restarts it.

The decisions below are settled and both halves are built. What has **not** happened is a real link
drop on real hardware; see the exit criteria. Read [CLAUDE.md](../CLAUDE.md) and
[ROADMAP.md](ROADMAP.md) first.

## The coupling, precisely

**Android.** `Device.removeLink` finds `links.isEmpty()`
([`Device.kt:367`](../android/src/main/java/org/kde/kdeconnect/Device.kt:367)) and calls
`reloadPluginsFromSettings()`, which reaches `plugin.onDestroy()` at `:617`.
[`AudioStreamPlugin.onDestroy()`](../android/src/main/java/org/kde/kdeconnect/plugins/audiostream/AudioStreamPlugin.kt:94)
then sends `bye` with reason `device-disconnected`. All session state is held in the plugin instance
and dies with it.

**Desktop.** The same thing happens, which was the fact that shaped every decision here: `Device`
reloads plugins when its last link goes, so `~AudioStreamPlugin()` runs and `qDeleteAll(m_sessions)`
takes the sessions with it. Both ends tear down locally and independently.

**The `bye` mostly never arrives.** Android sends it through `device.sendPacket` - over the link that
just died. On a real drop it fails silently. `device-disconnected` reaches a peer only on deliberate
teardown: unpair, plugin disabled, app killed. Both ends learn about a genuine drop from their own
link loss, never from the wire. This is why the reason vocabulary matters less than it looks.

**The phone cannot keep a session alive across a drop, and should not try.** The media socket rides
the same Wi-Fi as the control link, so both are gone together. What has to survive on Android is not
the session but what the user can see and what the radio is doing: the notification and the Wi-Fi
lock. See D1 for why the `AudioTrack` is not on that list.

## What already exists, so it is not rebuilt

- **A foreground service.** `BackgroundService` is declared with
  `foregroundServiceType="connectedDevice"` at
  [`AndroidManifest.xml:107`](../android/src/main/AndroidManifest.xml:107) and covers the process for
  the whole session. The process is not being killed; the session is being torn down deliberately.
- **A Wi-Fi lock** at `WIFI_MODE_FULL_LOW_LATENCY`. MEASUREMENTS records it as necessary and **not
  sufficient**.
- **An ongoing notification and a session screen**, both verified on a real device.
- **Failure detection on the desktop.** `Session::offerTimedOut()` implements PROTOCOL.md's ten
  second rule and the pump sweeps for it, alongside `receiveTimedOut()` and `engineFailed()`. Phase B
  did not need to add a way to notice failure, only somewhere for the wish to outlive it.
- **`SessionState.kt` is a UI snapshot, not a lifetime holder.** An immutable data class of stats for
  the Compose screen. Do not mistake it for somewhere session ownership already lives.

## Decisions

### D1. Session lifetime lives in an intent, filed per direction, persisted in plugin config

The unit that outlives everything is not a session but a **standing wish for a stream in one
direction** - [`sessionintent.h`](../desktop/plugins/audiostream/sessionintent.h). A session is a
thing with sockets that dies with its plugin; an intent is a fact about what the user wants.

On the desktop it is written to plugin config, which already exists per device and survives both
plugin destruction and daemon restart.

**Rejected: a daemon-level singleton registry.** It would have to be told about pairing, unpairing
and device removal, all of which plugin config already handles by living under the device's
directory. A new subsystem to hold two booleans is not worth its own lifetime bugs.

**Rejected: holding intent only in memory on the plugin.** It does not survive what it exists to
survive. This is the bug, not a fix for it.

**On Android the holder is a device-keyed process singleton**
([`AudioStreamSessionHost`](../android/src/main/java/org/kde/kdeconnect/plugins/audiostream/AudioStreamSessionHost.kt))
that the plugin attaches to on load and detaches from in `onDestroy`, inverting the old ownership:
the plugin is a transport adapter and the holder owns the notification and the Wi-Fi lock.
**Rejected: scoping it to `BackgroundService`.** That service exists for discovery and the foreground
notification; its restarts are uncorrelated with session intent, so "the session survived" would be
defined by something unrelated to sessions.

**The holder is the only writer of the notification.** The plugin reports what it has and the holder
decides what is shown, because the two disagree exactly when it matters: a plugin being destroyed
publishes "nothing playing" at the same moment the holder is deliberately keeping the notification
up. Two writers on one notification id is a race whose visible form is a notification that flickers
or never leaves.

**`onDestroy` is not told why it ran**, which matters because a link drop should hold the screen open
and an unpair should not. The discriminator is `device.isReachable`: a device still reachable was not
dropped, it was disabled, unpaired, or the app is going away.

**Rejected: carrying the `AudioTrack` across the gap.** It would remove the audible re-open on
resume, but the track has a thread and sized buffers, the re-offer may negotiate different
parameters, and the process may be dozed in between. Real complexity for the smallest part of the
continuity win. The notification and the radio are the parts that matter.

### D1b. The audio node is parked, not destroyed

**The node is what applications are attached to.** Destroying it on a teardown the intent expects to
recover from takes the user's output device away; PipeWire rescues every stream onto some other sink,
and when the stream comes back nothing moves them home. The audio returns to a device nobody is
listening to.

This was found the only way it could be. Recovery was working - new session, packets flowing - while
the person testing it said "it was working and now its not", because their game had been moved to an
output that was not connected to anything. The stream recovering and the user hearing it are
different things.

So a recoverable teardown parks `Session::engine` per direction and the resuming session adopts it.
The format travels with it, because a running node cannot be reshaped: a re-offer that negotiated
anything different starts a fresh one. The park is discarded when the intent is cleared or gives up -
an output device nothing will ever carry away is worse than no device.

Two consequences worth stating. The stale audio applications played into the node while nothing was
draining it is dropped on adopt. And a teardown that will be recovered from no longer posts a
"stopped playing" notification, because it has not stopped.

**The park dies with the plugin**, so a control link that stays down long enough to unload the plugin
does take the node with it. That is the right answer - the device really is gone - and it means the
parking covers blips, which is what the link actually does.

### D2. The seam is intent, attach, detach, reason - and nothing else

Scoped to what `audiostream` needs, with audio kept out of its vocabulary and its types. The test for
whether the line was drawn correctly is concrete: nothing shaped like a buffer, a codec, a track or a
sample rate may appear in the layer. `sessionintent.h` keys on direction strings for exactly this
reason, and does not include `session.h`.

This is a **stated bet, not a settled question.** Phase C is the second consumer and the first honest
evidence. The bet is cheap to lose because the layer is one header.

### D3. Intent is the trigger; the link is the timer

`autoStart` was a standing config flag consulted on every connect, and it could not tell a dropped
link from a user pressing Stop - so flapping the link after a deliberate stop resurrected the stream.
It is now a **seed** for an intent, not a trigger for an offer.

- `start()` records intent **before** offering. If the first attempt fails there must still be
  something that says the user wants it, or the failure is also the end of the wish.
- `stop()` clears it. Stop means stop.
- **Link-up is the retry trigger, not a timer.** The link coming back rebuilds the plugin,
  `connected()` reloads the intent, and the peer's `capabilities` are the first moment an offer can
  legally be made. **Rejected: a reconnect timer in the plugin.** The control link already has its
  own reconnect; a second one layered over it only double-counts.
- **Backoff applies only to negotiation failure** - a refused answer, a media socket that dies, an
  offer nobody answers. Four attempts at 1s, 2s, 5s, 10s, then the intent is cleared with a reason.
  About eighteen seconds: long enough to ride out a roaming Wi-Fi handover, short enough that a user
  watching the notification sees it resolve.
- **Reaching a stream refreshes the budget**, or a link that flaps four times over an evening gives
  up on the fifth.
- The existing `no-transport` re-offer over `tls-tcp` is its own retry and does not spend budget.

**A daemon epoch separates the two cases that look identical from inside a plugin being
constructed:** a link that dropped and came back, where the wish is still live, and a daemon that
restarted, where honouring a stored wish would start somebody's audio unasked. Intent carries the
epoch of the daemon process that recorded it and is dropped on restore if it does not match. Only
`autoStart` means "always", and it is a setting, not an intent.

### D4. Terminal reasons are the ones that mean "do not come back"

`user-stopped`, `no-audio-device`, `denied`, `unsupported-codec`. They clear the intent however much
budget is left: the peer has said not to come back, and spending four more offers arguing with it is
not recovery.

**The set is decided twice** - `sessionintent.h` on the desktop and `ResumePolicy.kt` on the phone -
and the two agreeing is a convention, not something the build enforces. Each half's test states the
set literally and names the other file. That is a speed bump, not a guarantee: if the two ever
disagree the symptom appears on neither end alone, only in the pair, as a phone clearing its screen
while the desktop is still re-offering.

Everything else is the link being a link and keeps the intent: `transport-failed`, `error`, `busy`,
`no-transport`, and a locally inferred drop.

**`device-disconnected` stays in the vocabulary and is explicitly recoverable.** It names the path
Phase B exists to make survivable, and per the note above it barely arrives at all. Retiring it was
considered and rejected: it is still correct on the deliberate-teardown paths where it does arrive,
and a wire change with no behavioural gain is not worth spending.

### D5. States

`Idle -> Requested -> Negotiating -> Streaming -> Interrupted -> Retrying -> Stopped(reason)`.

`Interrupted` and `Retrying` are distinct because only the second spends budget. **Link-down is a
condition, not a state**: it moves `Streaming -> Interrupted` and gates `Retrying`. Doze and process
recreation both enter as `Interrupted` with different reasons, which is what will make the telemetry
legible. `Session::State` on the desktop remains the narrower wire-facing enum
(`Offered`/`Negotiated`/`Closed`); these are the lifetime states above it.

## Built

**Recovery, on the desktop.** [`sessionintent.h`](../desktop/plugins/audiostream/sessionintent.h) and
its wiring into `AudioStreamPlugin`: intent recorded on `start`, cleared on `stop`, reloaded in
`connected()`, realised in `handleCapabilities()`, judged in `closeSession()`. The desktop half alone
is what makes the `to-peer` direction recover, because the phone already accepts a fresh offer.

**Continuity, on the phone.** `AudioStreamSessionHost` and `ResumePolicy`. A dropped link with audio
playing holds the notification and the Wi-Fi lock for 45 seconds - sized to outlast the desktop's
eighteen second retry budget plus the control link's own reconnect - and a resume inside that window
closes it silently, because a user who saw nothing go wrong should not be told anything went right.

**Reasons reach the user, on both ends.** The phone posts a dismissible notification saying what
happened in plain language; the desktop appends the same to its `KNotification`. Neither says
anything when the user pressed Stop themselves.

**`audiostream-dev.sh` addresses one device explicitly.** It used to end its lookup in `head -1`, so
with two phones paired it silently picked one and every observation made through it was suspect
without saying so. Ambiguity is a hard error now; `CONDUIT_DEVICE` resolves it.

## Not built

- **A real link drop has never been run.** Everything above is unit-tested and nothing above has been
  seen working on hardware. This is the gap that matters.
- Carrying the `AudioTrack` across the gap, so a resume is inaudible rather than merely silent about
  itself. Rejected above with reasons; revisit if the re-open turns out to be what people notice.
- The D5 states as an explicit machine with telemetry. The vocabulary is fixed; nothing emits it yet.
- Anything that makes the phone able to offer. That is Phase C.

## Constraints that bound the work

- **Wire changes ride with the code.** A transport timeout was once changed in
  [PROTOCOL.md](PROTOCOL.md) alone and the desktop kept the old behaviour for a day.
- **The test phone is SDK 33.** Foreground service types are only enforced from 34, so whether a
  background-arriving offer can take `mediaPlayback` **cannot be answered on this hardware**. Out of
  scope rather than guessed at.
- **The test phone is a Xiaomi.** Its battery management will dominate any long soak. A soak result is
  not portable unless it states whether that was disabled, and disabling it makes the result less
  representative, not more.

## Out of scope

The send path (Phase C), any `mediaPlayback` service type, and the transfer manager.

## Exit criteria

- [x] A session survives a control-link drop and resumes without a hand-written D-Bus call -
      **verified on hardware**, see below.
- [x] Temporary network loss produces either recovery or one clear user-visible failure - the budget
      is bounded, and exhausting it posts a notification saying so.
- [x] Every teardown path records a reason and the reason reaches the user interface.
- [x] Session lifetime is expressed in a layer whose vocabulary does not mention audio.

## Verified on hardware

POCO X6 5G (SDK 33), Wi-Fi switched off with `adb shell svc wifi disable` for 8 seconds with a tone
playing, desktop daemon from the build tree, one other phone paired and idle.

- The phone opened the resume window **1ms before** the teardown it was reacting to, held the Wi-Fi
  lock through the gap, and kept the notification up. `link is back ... inside the resume window`,
  then a new session 6 seconds later.
- The desktop's PipeWire node kept the same id across the whole drop, and World of Warcraft plus
  four Firefox streams stayed attached to it. The default sink never moved.
- Door to door, about 15 seconds from Wi-Fi returning to audio playing again.

**The first run of this test failed**, and it is why the trigger moved. The window had been hung on
the plugin being destroyed; the control link went on reporting the device reachable for over a minute
after the media socket died, so `detach` never ran, the Wi-Fi lock was released into the gap and the
notification disappeared. The unit tests had passed because they called `detach` directly - they
encoded the same wrong model as the code.
