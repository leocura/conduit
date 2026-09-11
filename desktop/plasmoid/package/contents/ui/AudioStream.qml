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

    readonly property var sessions: {
        if (!plugin) {
            return [];
        }
        // Empty until the first D-Bus reply lands, and JSON.parse throws on an empty string
        const json = plugin.sessionsJson;
        return json.length > 0 ? JSON.parse(json) : [];
    }

    function sessionFor(sending): var {
        for (let i = 0; i < sessions.length; ++i) {
            if (sessions[i].localSends === sending) {
                return sessions[i];
            }
        }
        return null;
    }

    /// The session that carries this desktop's audio to the device, or null.
    readonly property var playingSession: sessionFor(true)

    /// The session that brings the device's audio here as a recording source, or null.
    readonly property var recordingSession: sessionFor(false)

    /*
     * True only once the link is bad enough to hear. The threshold is the one the device page uses,
     * from the loss sweep in docs/MEASUREMENTS.md - below it the concealment covers the gaps, and a
     * warning would send the user looking for a fault they cannot hear.
     */
    readonly property bool struggling: {
        const session = recordingSession;
        if (!session || session.packetsReceived === undefined) {
            return false;
        }
        const expected = session.packetsReceived + session.packetsLost;
        return expected > 0 && session.packetsLost / expected > 0.15;
    }

    function toggle(): void {
        toggleDirection("to-peer");
    }

    function toggleDirection(direction): void {
        if (!plugin) {
            return;
        }
        const session = sessionFor(direction === "to-peer");
        if (session) {
            plugin.stop(session.sessionId);
        } else {
            plugin.start(direction);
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
