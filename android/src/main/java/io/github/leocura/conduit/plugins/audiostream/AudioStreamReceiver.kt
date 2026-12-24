/*
 * SPDX-FileCopyrightText: 2026 leocura <leonardodearaujoaugusto@gmail.com>
 *
 * SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
*/
package io.github.leocura.conduit.plugins.audiostream

import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import io.github.leocura.conduit.Conduit

/** Backs the Stop action on the ongoing notification. */
class AudioStreamReceiver : BroadcastReceiver() {

    override fun onReceive(context: Context, intent: Intent) {
        if (intent.action != ACTION_STOP) {
            return
        }
        val deviceId = intent.getStringExtra(AudioStreamPlugin.DEVICE_ID_KEY) ?: return
        val sessionId = intent.getStringExtra(SESSION_ID_EXTRA) ?: return

        val plugin = Conduit.getInstance()
            .getDevicePlugin(deviceId, AudioStreamPlugin::class.java)
        // A device that dropped between the tap and here has already torn its sessions down, but the
        // notification outlives the plugin, so it is cleared either way.
        plugin?.stopSession(sessionId) ?: AudioStreamNotification.hide(context, deviceId)
    }

    companion object {
        const val ACTION_STOP: String = "io.github.leocura.conduit.plugins.audiostream.stop"
        const val SESSION_ID_EXTRA: String = "sessionId"
    }
}
