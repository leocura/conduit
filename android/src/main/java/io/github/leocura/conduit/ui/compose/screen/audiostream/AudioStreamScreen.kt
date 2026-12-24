/*
 * SPDX-FileCopyrightText: 2026 leocura <leonardodearaujoaugusto@gmail.com>
 *
 * SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
 */

package io.github.leocura.conduit.ui.compose.screen.audiostream

import androidx.compose.animation.AnimatedVisibility
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.Info
import androidx.compose.material.icons.filled.KeyboardArrowDown
import androidx.compose.material.icons.filled.KeyboardArrowUp
import androidx.compose.material3.Card
import androidx.compose.material3.CardDefaults
import androidx.compose.material3.FilledTonalButton
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Slider
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.dp
import io.github.leocura.conduit.plugins.audiostream.SessionState
import io.github.leocura.conduit.ui.compose.KdeTheme
import io.github.leocura.conduit.ui.compose.components.KdeBodyMediumText
import io.github.leocura.conduit.ui.compose.components.KdeBodySmallText
import io.github.leocura.conduit.ui.compose.components.KdeThemePreviews
import io.github.leocura.conduit.R

@Composable
fun AudioStreamScreen(
    sessions: List<SessionState>,
    peerName: String,
    contentPadding: PaddingValues,
    onStop: (String) -> Unit,
    onSetMuted: (String, Boolean) -> Unit,
    onSetVolume: (String, Float) -> Unit,
) {
    Surface(modifier = Modifier.fillMaxSize()) {
        Column(
            modifier = Modifier
                .fillMaxSize()
                .verticalScroll(rememberScrollState())
                .padding(contentPadding)
                .padding(horizontal = 16.dp, vertical = 8.dp),
            verticalArrangement = Arrangement.spacedBy(12.dp),
        ) {
            if (sessions.isEmpty()) {
                IdleCard(peerName = peerName)
            } else {
                sessions.forEach { session ->
                    SessionCard(
                        session = session,
                        peerName = peerName,
                        onStop = { onStop(session.id) },
                        onSetMuted = { onSetMuted(session.id, it) },
                        onSetVolume = { onSetVolume(session.id, it) },
                    )
                }
            }
            ExplainerCard()
        }
    }
}

/**
 * The empty state carries the one thing a phone-side user cannot guess: this end never offers, so
 * there is no button here that could start anything. Saying so is the difference between "broken"
 * and "waiting".
 */
@Composable
private fun IdleCard(peerName: String) {
    Card(modifier = Modifier.fillMaxWidth()) {
        Column(
            modifier = Modifier.padding(20.dp),
            horizontalAlignment = Alignment.CenterHorizontally,
            verticalArrangement = Arrangement.spacedBy(8.dp),
        ) {
            Icon(
                painter = painterResource(R.drawable.ic_audiostream_24dp),
                contentDescription = null,
                modifier = Modifier.size(40.dp),
                tint = MaterialTheme.colorScheme.onSurfaceVariant,
            )
            Text(
                text = stringResource(R.string.audiostream_idle_title),
                style = MaterialTheme.typography.titleMedium,
                textAlign = TextAlign.Center,
            )
            KdeBodyMediumText(
                text = stringResource(R.string.audiostream_idle_body, peerName),
                textAlign = TextAlign.Center,
            )
        }
    }
}

@Composable
private fun SessionCard(
    session: SessionState,
    peerName: String,
    onStop: () -> Unit,
    onSetMuted: (Boolean) -> Unit,
    onSetVolume: (Float) -> Unit,
) {
    var showDetails by remember { mutableStateOf(false) }

    Card(modifier = Modifier.fillMaxWidth()) {
        Column(
            modifier = Modifier.padding(16.dp),
            verticalArrangement = Arrangement.spacedBy(12.dp),
        ) {
            Row(verticalAlignment = Alignment.CenterVertically) {
                QualityDot(session.quality)
                Spacer(Modifier.width(12.dp))
                Column(modifier = Modifier.weight(1f)) {
                    Text(
                        text = stringResource(R.string.audiostream_playing_from, peerName),
                        style = MaterialTheme.typography.titleMedium,
                    )
                    KdeBodySmallText(text = stringResource(session.quality.labelRes()))
                }
            }

            VolumeRow(
                volume = session.volume,
                muted = session.muted,
                onSetMuted = onSetMuted,
                onSetVolume = onSetVolume,
            )

            Row(
                modifier = Modifier.fillMaxWidth(),
                horizontalArrangement = Arrangement.spacedBy(8.dp),
                verticalAlignment = Alignment.CenterVertically,
            ) {
                FilledTonalButton(onClick = onStop) {
                    Text(stringResource(R.string.audiostream_stop))
                }
                Spacer(Modifier.weight(1f))
                TextButton(onClick = { showDetails = !showDetails }) {
                    Text(stringResource(R.string.audiostream_details))
                    Icon(
                        imageVector = if (showDetails) {
                            Icons.Default.KeyboardArrowUp
                        } else {
                            Icons.Default.KeyboardArrowDown
                        },
                        contentDescription = null,
                    )
                }
            }

            AnimatedVisibility(visible = showDetails) {
                Details(session)
            }
        }
    }
}

@Composable
private fun VolumeRow(
    volume: Float,
    muted: Boolean,
    onSetMuted: (Boolean) -> Unit,
    onSetVolume: (Float) -> Unit,
) {
    Row(verticalAlignment = Alignment.CenterVertically) {
        IconButton(onClick = { onSetMuted(!muted) }) {
            Icon(
                painter = painterResource(
                    if (muted) R.drawable.ic_volume_mute else R.drawable.ic_volume
                ),
                contentDescription = stringResource(
                    if (muted) R.string.audiostream_unmute else R.string.audiostream_mute
                ),
            )
        }
        Slider(
            value = volume,
            onValueChange = onSetVolume,
            enabled = !muted,
            modifier = Modifier.weight(1f),
        )
    }
}

/**
 * Every number the stats packet carries, each with what it means next to it. The raw values are kept
 * because they are what MEASUREMENTS.md and the desktop log talk about, so a user reporting a
 * problem and a developer reading a trace are looking at the same figures.
 */
@Composable
private fun Details(session: SessionState) {
    Column(verticalArrangement = Arrangement.spacedBy(10.dp)) {
        HorizontalDivider()
        DetailRow(
            label = stringResource(R.string.audiostream_detail_buffer),
            value = stringResource(
                R.string.audiostream_detail_buffer_value,
                session.bufferMs.toInt(),
                session.targetMs.toInt(),
            ),
            hint = stringResource(R.string.audiostream_detail_buffer_hint),
        )
        DetailRow(
            label = stringResource(R.string.audiostream_detail_loss),
            value = stringResource(
                R.string.audiostream_detail_loss_value,
                session.lossRatio * 100.0,
                session.packetsLost,
            ),
            hint = stringResource(R.string.audiostream_detail_loss_hint),
        )
        DetailRow(
            label = stringResource(R.string.audiostream_detail_late),
            value = session.packetsLate.toString(),
            hint = stringResource(R.string.audiostream_detail_late_hint),
        )
        DetailRow(
            label = stringResource(R.string.audiostream_detail_jitter),
            value = stringResource(R.string.audiostream_detail_ms, session.jitterMs),
            hint = stringResource(R.string.audiostream_detail_jitter_hint),
        )
        DetailRow(
            label = stringResource(R.string.audiostream_detail_drift),
            value = stringResource(
                R.string.audiostream_detail_drift_value,
                session.driftPpm,
                session.resyncs,
            ),
            hint = stringResource(R.string.audiostream_detail_drift_hint),
        )
        DetailRow(
            label = stringResource(R.string.audiostream_detail_format),
            value = stringResource(
                R.string.audiostream_detail_format_value,
                session.codec,
                session.sampleRate / 1000,
                session.channels,
                session.frameMs,
            ),
            hint = stringResource(
                R.string.audiostream_detail_format_hint,
                session.transport,
                session.latencyProfile,
            ),
        )
    }
}

@Composable
private fun DetailRow(label: String, value: String, hint: String) {
    Column {
        Row(modifier = Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
            Text(
                text = label,
                style = MaterialTheme.typography.bodyMedium,
                modifier = Modifier.weight(1f),
            )
            Text(
                text = value,
                style = MaterialTheme.typography.bodyMedium,
                fontFamily = FontFamily.Monospace,
                color = MaterialTheme.colorScheme.onSurface,
            )
        }
        KdeBodySmallText(text = hint)
    }
}

@Composable
private fun QualityDot(quality: SessionState.Quality) {
    Box(
        modifier = Modifier
            .size(12.dp)
            .clip(CircleShape)
            .background(quality.color()),
    )
}

@Composable
private fun ExplainerCard() {
    Card(
        modifier = Modifier.fillMaxWidth(),
        colors = CardDefaults.cardColors(
            containerColor = MaterialTheme.colorScheme.surfaceVariant,
        ),
    ) {
        Row(modifier = Modifier.padding(16.dp)) {
            Icon(
                imageVector = Icons.Default.Info,
                contentDescription = null,
                tint = MaterialTheme.colorScheme.onSurfaceVariant,
            )
            Spacer(Modifier.width(12.dp))
            KdeBodySmallText(text = stringResource(R.string.audiostream_explainer))
        }
    }
}

private fun SessionState.Quality.labelRes(): Int = when (this) {
    SessionState.Quality.IDLE -> R.string.audiostream_quality_idle
    SessionState.Quality.CONNECTING -> R.string.audiostream_quality_connecting
    SessionState.Quality.GOOD -> R.string.audiostream_quality_good
    SessionState.Quality.FAIR -> R.string.audiostream_quality_fair
    SessionState.Quality.POOR -> R.string.audiostream_quality_poor
}

/**
 * Deliberately not red until it is actually bad. The loss sweep in MEASUREMENTS.md is inaudible up
 * to 15%, so a warning colour below that would be crying wolf at a stream nobody can fault by ear.
 */
@Composable
private fun SessionState.Quality.color(): Color = when (this) {
    SessionState.Quality.GOOD -> Color(0xFF4CAF50)
    SessionState.Quality.FAIR -> Color(0xFFFFA000)
    SessionState.Quality.POOR -> MaterialTheme.colorScheme.error
    else -> MaterialTheme.colorScheme.outline
}

@KdeThemePreviews
@Composable
private fun AudioStreamScreenPlayingPreview() {
    KdeTheme(context = LocalContext.current) {
        AudioStreamScreen(
            sessions = listOf(
                SessionState(
                    id = "s1",
                    direction = "to-peer",
                    codec = "opus",
                    sampleRate = 48000,
                    channels = 2,
                    frameMs = 20,
                    transport = "tls-tcp",
                    latencyProfile = "low",
                    mediaReady = true,
                    startedAtMs = 0L,
                    packetsReceived = 5984,
                    packetsLost = 3,
                    packetsLate = 0,
                    jitterMs = 1.2,
                    bufferMs = 31.5,
                    targetMs = 30.0,
                    concealedMs = 60.0,
                    driftPpm = 23.0,
                    resyncs = 0,
                    volume = 0.8f,
                    muted = false,
                )
            ),
            peerName = "workstation",
            contentPadding = PaddingValues(0.dp),
            onStop = {},
            onSetMuted = { _, _ -> },
            onSetVolume = { _, _ -> },
        )
    }
}

@KdeThemePreviews
@Composable
private fun AudioStreamScreenIdlePreview() {
    KdeTheme(context = LocalContext.current) {
        AudioStreamScreen(
            sessions = emptyList(),
            peerName = "workstation",
            contentPadding = PaddingValues(0.dp),
            onStop = {},
            onSetMuted = { _, _ -> },
            onSetVolume = { _, _ -> },
        )
    }
}
