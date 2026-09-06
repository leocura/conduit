/**
 * SPDX-FileCopyrightText: 2026 leocura <leonardodearaujoaugusto@gmail.com>
 *
 * SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
 */

pragma ComponentBehavior: Bound

import QtQuick

import io.github.leocura.conduit as KDEConnect

QtObject {
    id: root

    required property KDEConnect.DeviceDbusInterface device

    readonly property alias available: checker.available

    readonly property KDEConnect.PluginChecker pluginChecker: KDEConnect.PluginChecker {
        id: checker
        pluginName: "audiostream"
        device: root.device
    }

    // Untyped on purpose: only the factory is a registered QML type, the interface it returns is not
    property var plugin: null

    /// The session that carries this desktop's audio to the device, or null.
    readonly property var playingSession: {
        if (!plugin) {
            return null;
        }
        // Empty until the first D-Bus reply lands, and JSON.parse throws on an empty string
        const json = plugin.sessionsJson;
        if (json.length === 0) {
            return null;
        }
        const sessions = JSON.parse(json);
        for (let i = 0; i < sessions.length; ++i) {
            if (sessions[i].localSends) {
                return sessions[i];
            }
        }
        return null;
    }

    function toggle(): void {
        if (!plugin) {
            return;
        }
        if (playingSession) {
            plugin.stop(playingSession.sessionId);
        } else {
            plugin.start("to-peer");
        }
    }

    onAvailableChanged: {
        if (available) {
            plugin = KDEConnect.AudioStreamDbusInterfaceFactory.create(device.id());
        } else {
            plugin = null;
        }
    }
}
