/*
 * SPDX-FileCopyrightText: 2026 leocura <leonardodearaujoaugusto@gmail.com>
 *
 * SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
*/
package io.github.leocura.conduit.plugins.audiostream

import android.content.Context
import android.net.wifi.WifiManager
import android.os.Build
import android.util.Log
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import java.util.concurrent.ConcurrentHashMap

/**
 * What is left of a stream when the plugin carrying it is gone.
 *
 * A plugin instance dies with the control link, so everything it owns dies with a dropped Wi-Fi link
 * too: the notification vanishes, the Wi-Fi lock is released, and the user watches the stream
 * disappear from their phone while the desktop is still trying to bring it back. This outlives the
 * plugin and holds the two things that must not blink across that gap - the notification and the
 * radio.
 *
 * It does **not** provide recovery. The desktop re-offers and the phone accepts, which works with or
 * without this; what this buys is continuity. Keyed by device, because two phones-worth of session
 * can never be the same session.
 *
 * **It is the only writer of the audiostream notification.** The plugin reports what it has and this
 * decides what is shown, because the two disagree exactly when it matters: a plugin being destroyed
 * says "no sessions" at the same moment this says "hold on, it is coming back".
 */
internal object AudioStreamSessionHost {

    private class Holder(
        var peerName: String,
        var wifiLock: WifiManager.WifiLock? = null,
        var grace: Job? = null,
        /** True between a recoverable teardown and either a resume or the window expiring. */
        var resuming: Boolean = false,
    )

    private val holders = ConcurrentHashMap<String, Holder>()
    private val scope = CoroutineScope(Dispatchers.Default + SupervisorJob())

    /**
     * A plugin for this device has loaded. If a grace window was open, this is the resume it was
     * held for: it closes silently, because the notification was never taken down and a user who saw
     * nothing go wrong should not be told anything went right.
     */
    fun attach(deviceId: String, peerName: String) {
        val holder = holders.getOrPut(deviceId) { Holder(peerName) }
        holder.peerName = peerName
        if (holder.resuming) {
            Log.i(LOG_TAG, "link is back for $deviceId inside the resume window")
        }
        holder.grace?.cancel()
        holder.grace = null
        holder.resuming = false
    }

    /**
     * A plugin for this device is going away.
     *
     * @param hadLiveSessions nothing is held open for a plugin that was idle.
     * @param linkLost false when the plugin is being unloaded deliberately - disabled in settings,
     *        unpaired, the app shutting down. `onDestroy` is not told why it ran, so the plugin
     *        passes what it can see: a device that is still reachable was not dropped.
     */
    fun detach(context: Context, deviceId: String, peerName: String, hadLiveSessions: Boolean, linkLost: Boolean) {
        val holder = holders[deviceId] ?: return
        holder.peerName = peerName

        // A deliberate unload ends everything, including a window a media failure opened moments
        // ago: unpairing while the stream was already stuttering still means unpair.
        if (!linkLost) {
            forget(context, deviceId, hideNotification = true)
            return
        }

        // By the time a link drop is noticed the media socket has usually already failed and opened
        // the window. This is the backstop for the cases where it has not: a session with no media
        // socket, or a link that went before anything was carried over it.
        if (holder.resuming) {
            return
        }
        if (!hadLiveSessions) {
            forget(context, deviceId, hideNotification = true)
            return
        }
        openResumeWindow(context, deviceId, peerName)
    }

    /** The plugin has a session playing. */
    fun showPlaying(context: Context, deviceId: String, peerName: String, session: SessionState) {
        val holder = holders.getOrPut(deviceId) { Holder(peerName) }
        holder.peerName = peerName
        holder.grace?.cancel()
        holder.grace = null
        holder.resuming = false
        AudioStreamNotification.show(context, deviceId, peerName, session)
    }

    /**
     * The plugin has nothing playing. Whether that is worth clearing the screen for is this object's
     * decision, not the plugin's: mid-resume it is not.
     */
    fun showIdle(context: Context, deviceId: String) {
        if (isResuming(deviceId)) {
            return
        }
        AudioStreamNotification.hide(context, deviceId)
    }

    /**
     * A session ended. **This is where the resume window opens**, not [detach].
     *
     * The first version hung the window on the plugin being destroyed, assuming a dropped link
     * destroys the plugin. Measured against a real phone with its Wi-Fi switched off, the control
     * link went on reporting the device reachable for over a minute while the media socket had
     * already died and the desktop was re-offering. `detach` never ran, so the window never opened,
     * the Wi-Fi lock was released into the gap it exists to cover and the notification disappeared -
     * the exact failure this class was written to prevent.
     *
     * The media socket dies first and it dies every time. That is the signal.
     *
     * **Must be called before the plugin releases anything**, or the ordering defeats it: the lock
     * and the notification are given up by the paths that run on the way to here.
     */
    fun noteSessionEnded(context: Context, deviceId: String, peerName: String, reason: String) {
        val holder = holders.getOrPut(deviceId) { Holder(peerName) }
        holder.peerName = peerName

        if (ResumePolicy.isTerminal(reason)) {
            holder.grace?.cancel()
            holder.grace = null
            holder.resuming = false
            if (reason != USER_STOPPED_REASON) {
                // Nobody needs telling about the one they asked for.
                AudioStreamNotification.showEnded(context, deviceId, peerName, reason)
            }
            return
        }

        openResumeWindow(context, deviceId, peerName)
    }

    /**
     * Holds the notification and the radio for a stream the other end is expected to bring back.
     * Idempotent: a media socket failing and the link dropping a minute later are one interruption,
     * not two, and the second must not restart the clock.
     */
    private fun openResumeWindow(context: Context, deviceId: String, peerName: String) {
        val holder = holders.getOrPut(deviceId) { Holder(peerName) }
        if (holder.resuming) {
            return
        }
        holder.resuming = true
        AudioStreamNotification.showResuming(context, deviceId, peerName)
        Log.i(LOG_TAG, "holding $deviceId for ${ResumePolicy.GRACE_MS}ms, waiting for the stream to come back")

        holder.grace?.cancel()
        holder.grace = scope.launch {
            delay(ResumePolicy.GRACE_MS)
            Log.i(LOG_TAG, "resume window for $deviceId expired")
            // Left on screen deliberately, and dismissible: the stream stopping is the thing the
            // user needs told, and taking the notification away silently is how they end up
            // discovering it by noticing the silence.
            AudioStreamNotification.showEnded(context, deviceId, peerName, TIMED_OUT_REASON)
            forget(context, deviceId, hideNotification = false)
        }
    }

    /** True while the notification is showing a resume that has not happened yet. */
    fun isResuming(deviceId: String): Boolean = holders[deviceId]?.resuming == true

    /**
     * Held for as long as audio might be arriving, which is longer than a session lasts: the gap
     * between losing the link and the desktop's re-offer is exactly when the radio must not park.
     */
    fun acquireWifiLock(context: Context, deviceId: String) {
        val holder = holders.getOrPut(deviceId) { Holder("") }
        if (holder.wifiLock != null) {
            return
        }
        val wifi = context.applicationContext.getSystemService(Context.WIFI_SERVICE) as? WifiManager ?: return
        val mode = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
            WifiManager.WIFI_MODE_FULL_LOW_LATENCY
        } else {
            @Suppress("DEPRECATION")
            WifiManager.WIFI_MODE_FULL_HIGH_PERF
        }
        holder.wifiLock = wifi.createWifiLock(mode, "kdeconnect:audiostream").apply {
            setReferenceCounted(false)
            acquire()
        }
        Log.i(LOG_TAG, "wifi lock held for $deviceId, mode $mode")
    }

    /** A plugin going idle does not end a resume window, so it does not end the lock either. */
    fun releaseWifiLockIfNotResuming(deviceId: String) {
        if (isResuming(deviceId)) {
            return
        }
        releaseWifiLock(deviceId)
    }

    private fun releaseWifiLock(deviceId: String) {
        val holder = holders[deviceId] ?: return
        holder.wifiLock?.let {
            if (it.isHeld) {
                it.release()
            }
            Log.i(LOG_TAG, "wifi lock released for $deviceId")
        }
        holder.wifiLock = null
    }

    private fun forget(context: Context, deviceId: String, hideNotification: Boolean) {
        releaseWifiLock(deviceId)
        val holder = holders.remove(deviceId)
        holder?.grace?.cancel()
        if (hideNotification) {
            AudioStreamNotification.hide(context, deviceId)
        }
    }

    private const val USER_STOPPED_REASON = "user-stopped"

    /** What an expired resume window is reported as; no packet ever carried it. */
    private const val TIMED_OUT_REASON = "transport-failed"

    private const val LOG_TAG = "AudioStreamPlugin"
}
