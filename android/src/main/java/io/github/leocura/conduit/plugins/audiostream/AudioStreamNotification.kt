/*
 * SPDX-FileCopyrightText: 2026 leocura <leonardodearaujoaugusto@gmail.com>
 *
 * SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
*/
package io.github.leocura.conduit.plugins.audiostream

import android.app.PendingIntent
import android.content.Context
import android.content.Intent
import androidx.core.app.NotificationCompat
import androidx.core.app.NotificationManagerCompat
import io.github.leocura.conduit.helpers.NotificationHelper
import io.github.leocura.conduit.R

/**
 * The only sign a stream is running when the app is not open.
 *
 * Without it a desktop can start playing through a phone in someone's pocket with nothing on screen
 * to say so and no way to stop it but unlocking, finding the app and walking to the device. That is
 * the gap this closes, so the Stop action matters more than the numbers next to it.
 */
internal object AudioStreamNotification {

    /**
     * Reposted on every stats tick, which is what keeps the summary line honest. The channel is
     * IMPORTANCE_LOW and the builder sets `onlyAlertOnce`, so a repost is silent.
     */
    fun show(context: Context, deviceId: String, peerName: String, session: SessionState) {
        val manager = NotificationManagerCompat.from(context)
        if (!manager.areNotificationsEnabled()) {
            return
        }

        val stop = Intent(context, AudioStreamReceiver::class.java).apply {
            action = AudioStreamReceiver.ACTION_STOP
            addFlags(Intent.FLAG_RECEIVER_FOREGROUND)
            putExtra(AudioStreamPlugin.DEVICE_ID_KEY, deviceId)
            putExtra(AudioStreamReceiver.SESSION_ID_EXTRA, session.id)
        }
        val stopIntent = PendingIntent.getBroadcast(
            context,
            session.id.hashCode(),
            stop,
            PendingIntent.FLAG_UPDATE_CURRENT or PendingIntent.FLAG_IMMUTABLE,
        )

        val summary = if (session.mediaReady && session.packetsReceived > 0L) {
            context.getString(
                R.string.audiostream_notification_summary,
                session.bufferMs.toInt(),
                session.lossRatio * 100.0,
            )
        } else {
            context.getString(R.string.audiostream_quality_connecting)
        }

        val notification = NotificationCompat.Builder(context, NotificationHelper.Channels.MEDIA_CONTROL)
            .setSmallIcon(R.drawable.ic_audiostream_24dp)
            .setContentTitle(context.getString(R.string.audiostream_playing_from, peerName))
            .setContentText(summary)
            .setContentIntent(openIntent(context, deviceId))
            .addAction(R.drawable.ic_stop, context.getString(R.string.audiostream_stop), stopIntent)
            .setOngoing(true)
            .setOnlyAlertOnce(true)
            .setShowWhen(false)
            .build()

        manager.notify(notificationId(deviceId), notification)
    }

    /**
     * The link is gone but the desktop is expected to re-offer. Ongoing and without a Stop action:
     * there is no session to stop, and offering a button that does nothing is worse than no button.
     */
    fun showResuming(context: Context, deviceId: String, peerName: String) {
        val manager = NotificationManagerCompat.from(context)
        if (!manager.areNotificationsEnabled()) {
            return
        }
        val notification = NotificationCompat.Builder(context, NotificationHelper.Channels.MEDIA_CONTROL)
            .setSmallIcon(R.drawable.ic_audiostream_24dp)
            .setContentTitle(context.getString(R.string.audiostream_playing_from, peerName))
            .setContentText(context.getString(R.string.audiostream_reconnecting))
            .setContentIntent(openIntent(context, deviceId))
            .setOngoing(true)
            .setOnlyAlertOnce(true)
            .setShowWhen(false)
            .build()
        manager.notify(notificationId(deviceId), notification)
    }

    /**
     * The stream is not coming back, and why.
     *
     * Not ongoing, so it can be swiped away. This is the only place a teardown reason reaches the
     * user; without it a stream ends by the notification disappearing, and the way anyone finds out
     * is by noticing the silence.
     */
    fun showEnded(context: Context, deviceId: String, peerName: String, reason: String) {
        val manager = NotificationManagerCompat.from(context)
        if (!manager.areNotificationsEnabled()) {
            return
        }
        val notification = NotificationCompat.Builder(context, NotificationHelper.Channels.MEDIA_CONTROL)
            .setSmallIcon(R.drawable.ic_audiostream_24dp)
            .setContentTitle(context.getString(R.string.audiostream_ended_from, peerName))
            .setContentText(context.getString(reasonText(reason)))
            .setContentIntent(openIntent(context, deviceId))
            .setOngoing(false)
            .setAutoCancel(true)
            .setOnlyAlertOnce(true)
            .build()
        manager.notify(notificationId(deviceId), notification)
    }

    /**
     * Plain language, not the wire word. `transport-failed` is what the protocol calls it and means
     * nothing to whoever is holding the phone.
     */
    private fun reasonText(reason: String): Int = when (reason) {
        "transport-failed", "device-disconnected" -> R.string.audiostream_ended_connection
        "no-audio-device" -> R.string.audiostream_ended_no_audio_device
        "denied", "unsupported-codec" -> R.string.audiostream_ended_refused
        else -> R.string.audiostream_ended_error
    }

    private fun openIntent(context: Context, deviceId: String): PendingIntent {
        val open = Intent(context, AudioStreamActivity::class.java).apply {
            putExtra(AudioStreamPlugin.DEVICE_ID_KEY, deviceId)
            flags = Intent.FLAG_ACTIVITY_NEW_TASK or Intent.FLAG_ACTIVITY_CLEAR_TOP
        }
        return PendingIntent.getActivity(
            context,
            deviceId.hashCode(),
            open,
            PendingIntent.FLAG_UPDATE_CURRENT or PendingIntent.FLAG_IMMUTABLE,
        )
    }

    fun hide(context: Context, deviceId: String) {
        NotificationManagerCompat.from(context).cancel(notificationId(deviceId))
    }

    /** One per device, not one per session: only one direction can ever play here. */
    private fun notificationId(deviceId: String): Int = deviceId.hashCode()
}
