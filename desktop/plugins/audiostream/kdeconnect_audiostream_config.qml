/**
 * SPDX-FileCopyrightText: 2026 leocura <leonardodearaujoaugusto@gmail.com>
 *
 * SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
 */

import QtQuick 2.15
import QtQuick.Controls 2.15 as QQC2
import QtQuick.Layouts 1.15
import org.kde.kirigami 2.20 as Kirigami
import io.github.leocura.conduit 1.0

Kirigami.ScrollablePage {
    property string device

    readonly property var profiles: ["low", "balanced", "stable"]
    readonly property var directions: ["to-peer", "from-peer"]

    Kirigami.FormLayout {

        KdeConnectPluginConfig {
            id: config
            deviceId: device
            pluginName: "kdeconnect_audiostream"
        }

        Component.onCompleted: {
            profile.currentIndex = Math.max(0, profiles.indexOf(config.getString("latencyProfile", "low")))
            direction.currentIndex = Math.max(0, directions.indexOf(config.getString("defaultDirection", "to-peer")))
            autoStart.checked = config.getBool("autoStart", false)
            allowReceive.checked = config.getBool("allowReceive", true)
        }

        QQC2.ComboBox {
            id: profile
            Kirigami.FormData.label: i18nd("kdeconnect-plugins", "Latency profile:")
            focus: true
            model: [
                i18nd("kdeconnect-plugins", "Low - about 50 ms, for anything interactive"),
                i18nd("kdeconnect-plugins", "Balanced - about 120 ms"),
                i18nd("kdeconnect-plugins", "Stable - about 250 ms, for a difficult network")
            ]
            onActivated: config.set("latencyProfile", profiles[currentIndex])
            KeyNavigation.down: direction
        }

        QQC2.Label {
            Layout.maximumWidth: Kirigami.Units.gridUnit * 22
            wrapMode: Text.Wrap
            opacity: 0.7
            font: Kirigami.Theme.smallFont
            text: i18nd("kdeconnect-plugins",
                        "This sets how much audio is held back to absorb an uneven network. Lower is more responsive; higher survives a worse connection. It is a starting point, not a cap - the buffer grows on its own when the link needs it.")
        }

        QQC2.ComboBox {
            id: direction
            Kirigami.FormData.label: i18nd("kdeconnect-plugins", "Start:")
            model: [
                i18nd("kdeconnect-plugins", "Sending this computer's audio to the device"),
                i18nd("kdeconnect-plugins", "Receiving the device's audio")
            ]
            onActivated: config.set("defaultDirection", directions[currentIndex])
            KeyNavigation.down: autoStart
        }

        QQC2.CheckBox {
            id: autoStart
            text: i18nd("kdeconnect-plugins", "Start automatically when the device connects")
            onClicked: config.set("autoStart", checked)
            KeyNavigation.down: allowReceive
        }

        QQC2.CheckBox {
            id: allowReceive
            text: i18nd("kdeconnect-plugins", "Let the device send audio to this computer")
            onClicked: config.set("allowReceive", checked)
        }

        QQC2.Label {
            Layout.maximumWidth: Kirigami.Units.gridUnit * 22
            wrapMode: Text.Wrap
            text: i18nd("kdeconnect-plugins",
                        "The device's audio arrives as a microphone. Turning this off removes it, and the device can no longer offer to send.")
        }
    }
}
