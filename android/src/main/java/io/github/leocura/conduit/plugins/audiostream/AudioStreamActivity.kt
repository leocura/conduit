/*
 * SPDX-FileCopyrightText: 2026 leocura <leonardodearaujoaugusto@gmail.com>
 *
 * SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
*/
package io.github.leocura.conduit.plugins.audiostream

import android.os.Bundle
import androidx.activity.compose.setContent
import androidx.activity.enableEdgeToEdge
import androidx.appcompat.app.AppCompatActivity
import androidx.compose.material3.Scaffold
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.remember
import androidx.compose.ui.res.stringResource
import kotlinx.coroutines.flow.MutableStateFlow
import io.github.leocura.conduit.Conduit
import io.github.leocura.conduit.ui.compose.KdeTheme
import io.github.leocura.conduit.ui.compose.KdeTopAppBar
import io.github.leocura.conduit.ui.compose.screen.audiostream.AudioStreamScreen
import io.github.leocura.conduit.R

class AudioStreamActivity : AppCompatActivity() {

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)

        enableEdgeToEdge()

        val deviceId = intent.getStringExtra(AudioStreamPlugin.DEVICE_ID_KEY)

        setContent {
            // Looked up once per composition rather than held in a field: the plugin instance is
            // replaced when the device reconnects, and an activity resumed after that must not go on
            // driving the dead one.
            val plugin = Conduit.getInstance()
                .getDevicePlugin(deviceId, AudioStreamPlugin::class.java)

            // A device that went away has no plugin and so no flow. An empty one keeps the screen
            // showing its idle state instead of blanking.
            val empty = remember { MutableStateFlow(emptyList<SessionState>()) }
            val sessions by (plugin?.sessionStates ?: empty).collectAsState()

            KdeTheme(this) {
                Scaffold(
                    topBar = {
                        KdeTopAppBar(
                            title = stringResource(R.string.pref_plugin_audiostream),
                            subTitle = plugin?.peerName,
                            navIconOnClick = { onBackPressedDispatcher.onBackPressed() },
                        )
                    }
                ) { padding ->
                    AudioStreamScreen(
                        sessions = sessions,
                        peerName = plugin?.peerName.orEmpty(),
                        contentPadding = padding,
                        onStop = { plugin?.stopSession(it) },
                        onSetMuted = { id, muted -> plugin?.setMuted(id, muted) },
                        onSetVolume = { id, volume -> plugin?.setVolume(id, volume) },
                    )
                }
            }
        }
    }
}
