/*
 * SPDX-FileCopyrightText: 2026 Saul Cintero Chocarro <scintero@gmail.com>
 *
 * SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
 */

package io.github.leocura.conduit.ui.compose.extensions.device

import io.github.leocura.conduit.Device
import io.github.leocura.conduit.ui.compose.model.device.DeviceUiModel
import io.github.leocura.conduit.R

fun Device.toUiModel() = DeviceUiModel(
    id = deviceId,
    icon = iconDrawable,
    name = name,
    summaryRes = if (compareProtocolVersion() > 0) R.string.protocol_version_newer else 0,
    isReachable = isReachable,
    isPaired = isPaired
)