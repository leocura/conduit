/*
 * SPDX-FileCopyrightText: 2026 leocura <leonardodearaujoaugusto@gmail.com>
 *
 * SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
 */

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import io.github.leocura.conduit

Kirigami.ScrollablePage
{
    id: root
    title: i18nd("kdeconnect-app", "Audio stream")
    property QtObject pluginInterface
    property QtObject device

    // The plugin exposes its sessions as a JSON array, following remotesystemvolume's sinks. The
    // property is empty until the first D-Bus reply lands, and JSON.parse throws on an empty string.
    readonly property var sessions: {
        const json = pluginInterface ? pluginInterface.sessionsJson : "";
        return json.length > 0 ? JSON.parse(json) : [];
    }

    function sessionFor(sending) {
        for (let i = 0; i < sessions.length; ++i) {
            if (sessions[i].localSends === sending) {
                return sessions[i];
            }
        }
        return null;
    }

    ColumnLayout {
        spacing: Kirigami.Units.largeSpacing

        Repeater {
            model: [
                {
                    sending: true,
                    direction: "to-peer",
                    title: i18nd("kdeconnect-app", "Play this computer's audio on the device"),
                    hint: i18nd("kdeconnect-app", "Route individual applications to it from the volume mixer.")
                },
                {
                    sending: false,
                    direction: "from-peer",
                    title: i18nd("kdeconnect-app", "Use the device as a microphone"),
                    hint: i18nd("kdeconnect-app", "The device's audio appears as an ordinary recording device.")
                }
            ]

            delegate: Kirigami.AbstractCard {
                required property var modelData
                readonly property var session: root.sessionFor(modelData.sending)

                Layout.fillWidth: true

                contentItem: ColumnLayout {
                    spacing: Kirigami.Units.smallSpacing

                    RowLayout {
                        Layout.fillWidth: true

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 0

                            Kirigami.Heading {
                                level: 4
                                text: modelData.title
                                wrapMode: Text.Wrap
                                Layout.fillWidth: true
                            }

                            Label {
                                text: modelData.hint
                                opacity: 0.7
                                wrapMode: Text.Wrap
                                Layout.fillWidth: true
                            }
                        }

                        Button {
                            text: session ? i18nd("kdeconnect-app", "Stop") : i18nd("kdeconnect-app", "Start")
                            icon.name: session ? "media-playback-stop" : "media-playback-start"
                            onClicked: {
                                if (session) {
                                    root.pluginInterface.stop(session.sessionId);
                                } else {
                                    root.pluginInterface.start(modelData.direction);
                                }
                            }
                        }
                    }

                    RowLayout {
                        visible: session !== null
                        Layout.fillWidth: true

                        Button {
                            icon.name: session && session.muted ? "player-volume-muted" : "player-volume"
                            onClicked: root.pluginInterface.setMuted(session.sessionId, !session.muted)
                        }

                        Slider {
                            Layout.fillWidth: true
                            from: 0
                            to: 1
                            value: session ? session.volume : 1
                            onMoved: root.pluginInterface.setVolume(session.sessionId, value)
                        }
                    }

                    Label {
                        visible: session !== null
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        opacity: 0.7
                        // bufferMs and the loss counters only exist on the end that plays the audio
                        text: {
                            if (!session) {
                                return "";
                            }
                            if (!session.mediaReady) {
                                return i18nd("kdeconnect-app", "Connecting...");
                            }
                            if (session.localSends) {
                                return i18nd("kdeconnect-app", "%1 profile, %2 packets sent",
                                             session.latencyProfile, session.packetsSent);
                            }
                            return i18nd("kdeconnect-app", "Buffer %1 ms, %2 lost, %3 late, drift %4 ppm",
                                         Math.round(session.bufferMs), session.packetsLost, session.packetsLate,
                                         Math.round(session.clockDriftPpm));
                        }
                    }
                }
            }
        }
    }
}
