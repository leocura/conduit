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
                id: card

                required property var modelData
                readonly property var session: root.sessionFor(modelData.sending)

                // Of everything that should have arrived, the share that did not. Only the receiving
                // end counts these; the sender learns loss from the peer's stats, which are not kept.
                readonly property real lossRatio: {
                    if (!session || session.packetsReceived === undefined) {
                        return 0;
                    }
                    const expected = session.packetsReceived + session.packetsLost;
                    return expected > 0 ? session.packetsLost / expected : 0;
                }

                /*
                 * The thresholds come from the loss sweep in docs/MEASUREMENTS.md: nothing is heard
                 * as a dropout up to 15%, and the bitrate only starts backing off around 5%. Warning
                 * colours below that would be crying wolf at a stream nobody can fault by ear.
                 */
                readonly property string qualityText: {
                    if (!session) {
                        return "";
                    }
                    if (!session.mediaReady) {
                        return i18nd("kdeconnect-app", "Connecting...");
                    }
                    if (session.localSends) {
                        return i18nd("kdeconnect-app", "Sending");
                    }
                    if (session.packetsReceived === undefined || session.packetsReceived === 0) {
                        return i18nd("kdeconnect-app", "Waiting for audio...");
                    }
                    if (lossRatio > 0.15) {
                        return i18nd("kdeconnect-app", "Poor connection, you may hear this");
                    }
                    if (lossRatio > 0.05) {
                        return i18nd("kdeconnect-app", "Losing some audio, filling the gaps in");
                    }
                    return i18nd("kdeconnect-app", "Playing normally");
                }

                readonly property color qualityColor: {
                    if (!session || !session.mediaReady || session.packetsReceived === 0) {
                        return Kirigami.Theme.disabledTextColor;
                    }
                    if (session.localSends) {
                        return Kirigami.Theme.positiveTextColor;
                    }
                    if (lossRatio > 0.15) {
                        return Kirigami.Theme.negativeTextColor;
                    }
                    if (lossRatio > 0.05) {
                        return Kirigami.Theme.neutralTextColor;
                    }
                    return Kirigami.Theme.positiveTextColor;
                }

                Layout.fillWidth: true

                contentItem: ColumnLayout {
                    spacing: Kirigami.Units.smallSpacing

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: Kirigami.Units.largeSpacing

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 0

                            Kirigami.Heading {
                                level: 4
                                text: card.modelData.title
                                wrapMode: Text.Wrap
                                Layout.fillWidth: true
                            }

                            Label {
                                text: card.modelData.hint
                                opacity: 0.7
                                wrapMode: Text.Wrap
                                Layout.fillWidth: true
                            }
                        }

                        Button {
                            text: card.session ? i18nd("kdeconnect-app", "Stop") : i18nd("kdeconnect-app", "Start")
                            icon.name: card.session ? "media-playback-stop" : "media-playback-start"
                            onClicked: {
                                if (card.session) {
                                    root.pluginInterface.stop(card.session.sessionId);
                                } else {
                                    root.pluginInterface.start(card.modelData.direction);
                                }
                            }
                        }
                    }

                    RowLayout {
                        visible: card.session !== null
                        Layout.fillWidth: true
                        Layout.topMargin: Kirigami.Units.smallSpacing
                        spacing: Kirigami.Units.smallSpacing

                        Rectangle {
                            implicitWidth: Kirigami.Units.gridUnit * 0.6
                            implicitHeight: implicitWidth
                            radius: implicitWidth / 2
                            color: card.qualityColor
                        }

                        Label {
                            text: card.qualityText
                            color: card.qualityColor
                            Layout.fillWidth: true
                            wrapMode: Text.Wrap
                        }
                    }

                    RowLayout {
                        visible: card.session !== null
                        Layout.fillWidth: true

                        Button {
                            icon.name: card.session && card.session.muted ? "player-volume-muted" : "player-volume"
                            display: AbstractButton.IconOnly
                            text: card.session && card.session.muted
                                ? i18nd("kdeconnect-app", "Unmute")
                                : i18nd("kdeconnect-app", "Mute")
                            ToolTip.visible: hovered
                            ToolTip.text: text
                            onClicked: root.pluginInterface.setMuted(card.session.sessionId, !card.session.muted)
                        }

                        Slider {
                            Layout.fillWidth: true
                            enabled: card.session && !card.session.muted
                            from: 0
                            to: 1
                            value: card.session ? card.session.volume : 1
                            onMoved: root.pluginInterface.setVolume(card.session.sessionId, value)
                        }
                    }

                    Button {
                        id: detailsButton

                        visible: card.session !== null
                        flat: true
                        checkable: true
                        text: i18nd("kdeconnect-app", "Details")
                        icon.name: checked ? "arrow-up" : "arrow-down"
                        Layout.topMargin: Kirigami.Units.smallSpacing
                    }

                    /*
                     * The raw figures are kept as they are because they are what MEASUREMENTS.md and
                     * the daemon log talk about, so a user reporting a problem and whoever reads the
                     * trace are looking at the same numbers. The line under each says what it means.
                     */
                    ColumnLayout {
                        visible: card.session !== null && detailsButton.checked
                        Layout.fillWidth: true
                        Layout.topMargin: Kirigami.Units.smallSpacing
                        spacing: Kirigami.Units.smallSpacing

                        Repeater {
                            model: {
                                if (!card.session) {
                                    return [];
                                }
                                const s = card.session;
                                const rows = [];
                                if (s.localSends) {
                                    rows.push({
                                        label: i18nd("kdeconnect-app", "Sent"),
                                        value: i18nd("kdeconnect-app", "%1 packets", s.packetsSent !== undefined ? s.packetsSent : 0),
                                        hint: i18nd("kdeconnect-app", "Encoded frames handed to the transport.")
                                    });
                                    rows.push({
                                        label: i18nd("kdeconnect-app", "Bitrate"),
                                        value: i18nd("kdeconnect-app", "%1 kbit/s", Math.round((s.bitrate !== undefined ? s.bitrate : 0) / 1000)),
                                        hint: i18nd("kdeconnect-app", "Backed off automatically when the link cannot keep up.")
                                    });
                                } else {
                                    rows.push({
                                        label: i18nd("kdeconnect-app", "Buffer"),
                                        value: i18nd("kdeconnect-app", "%1 / %2 ms", Math.round(s.bufferMs), Math.round(s.targetMs)),
                                        hint: i18nd("kdeconnect-app", "Audio held back to absorb network hiccups, against the target it aims for.")
                                    });
                                    rows.push({
                                        label: i18nd("kdeconnect-app", "Lost"),
                                        value: i18nd("kdeconnect-app", "%1% (%2)", (card.lossRatio * 100).toFixed(2), s.packetsLost),
                                        hint: i18nd("kdeconnect-app", "Never arrived. Missing audio is reconstructed, so a few percent is inaudible.")
                                    });
                                    rows.push({
                                        label: i18nd("kdeconnect-app", "Late"),
                                        value: String(s.packetsLate),
                                        hint: i18nd("kdeconnect-app", "Arrived after their moment to play had passed, and were discarded.")
                                    });
                                    rows.push({
                                        label: i18nd("kdeconnect-app", "Jitter"),
                                        value: i18nd("kdeconnect-app", "%1 ms", s.jitterMs.toFixed(1)),
                                        hint: i18nd("kdeconnect-app", "How unevenly packets arrive. The buffer grows to cover this.")
                                    });
                                    rows.push({
                                        label: i18nd("kdeconnect-app", "Clock drift"),
                                        value: i18nd("kdeconnect-app", "%1 ppm", Math.round(s.clockDriftPpm)),
                                        hint: i18nd("kdeconnect-app", "How far the two audio clocks run apart. Corrected by resampling.")
                                    });
                                }
                                rows.push({
                                    label: i18nd("kdeconnect-app", "Format"),
                                    value: i18nd("kdeconnect-app", "%1 %2 kHz, %3 ch, %4 ms",
                                                 s.codec, s.sampleRate / 1000, s.channels, s.frameMs),
                                    hint: i18nd("kdeconnect-app", "Carried over %1 on the %2 latency profile.",
                                                s.transport, s.latencyProfile)
                                });
                                return rows;
                            }

                            delegate: ColumnLayout {
                                id: detailRow

                                required property var modelData

                                Layout.fillWidth: true
                                spacing: 0

                                RowLayout {
                                    Layout.fillWidth: true
                                    spacing: Kirigami.Units.largeSpacing

                                    Label {
                                        text: detailRow.modelData.label
                                        Layout.fillWidth: true
                                    }

                                    Label {
                                        text: detailRow.modelData.value
                                        font.family: "monospace"
                                    }
                                }

                                Label {
                                    text: detailRow.modelData.hint
                                    opacity: 0.7
                                    font: Kirigami.Theme.smallFont
                                    wrapMode: Text.Wrap
                                    Layout.fillWidth: true
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}
