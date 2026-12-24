/**
 * SPDX-FileCopyrightText: 2013 Albert Vaca <albertvaka@gmail.com>
 * SPDX-FileCopyrightText: 2024 ivan tkachenko <me@ratijas.tk>
 *
 * SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
 */

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts

import org.kde.config as KConfig
import io.github.leocura.conduit as Conduit
import org.kde.kirigami as Kirigami
import org.kde.plasma.components as PlasmaComponents3
import org.kde.plasma.extras as PlasmaExtras

PlasmaExtras.Representation {
    id: kdeconnect

    property alias devicesModel: devicesView.model

    collapseMarginsHint: true

    Conduit.DevicesModel {
        id: allDevicesModel
    }

    Conduit.DevicesModel {
        id: pairedDevicesModel
        displayFilter: Conduit.DevicesModel.Paired
    }

    PlasmaComponents3.ScrollView {
        anchors.fill: parent
        contentWidth: availableWidth
        
        // Prevent horizontal scrollbar from appearing when vertical scrollbar shows/hides
        QQC2.ScrollBar.horizontal.policy: QQC2.ScrollBar.AlwaysOff

        contentItem: ListView {
            id: devicesView

            clip: true

            Layout.margins: 0

            delegate: DeviceDelegate {
                width: ListView.view.width - ListView.view.leftMargin - ListView.view.rightMargin
            }

            PlasmaExtras.PlaceholderMessage {
                width: parent.width
                anchors.centerIn: parent
                visible: devicesView.count === 0

                iconName: {
                    if (pairedDevicesModel.count >= 0) {
                        return pairedDevicesModel.count === 0 ? "edit-none" : "network-disconnect";
                    }
                    return "conduit";
                }

                text: {
                    if (pairedDevicesModel.count >= 0) {
                        return pairedDevicesModel.count === 0 ? i18n("No paired devices") : i18np("Paired device is unavailable", "All paired devices are unavailable", pairedDevicesModel.count)
                    } else if (allDevicesModel.count === 0) {
                        return i18n("Install Conduit on your Android device to integrate it with Plasma!")
                    }
                }
                helpfulAction: QQC2.Action {
                    text: i18n("Pair a Device…")
                    icon.name: "list-add"
                    onTriggered: Conduit.OpenConfig.openConfiguration()
                    enabled: pairedDevicesModel.count === 0
                }
            }
        }
    }
}
