/**
 * SPDX-FileCopyrightText: 2018 Nicolas Fella <nicolas.fella@gmx.de>
 * SPDX-FileCopyrightText: 2024 ivan tkachenko <me@ratijas.tk>
 *
 * SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
 */

pragma ComponentBehavior: Bound

import QtQuick

import io.github.leocura.conduit as Conduit

QtObject {
    id: root

    required property Conduit.DeviceDbusInterface device

    readonly property alias available: checker.available

    readonly property Conduit.PluginChecker pluginChecker: Conduit.PluginChecker {
        id: checker
        pluginName: "remotecommands"
        device: root.device
    }

    property Conduit.RemoteCommandsDbusInterface plugin:
        available ? Conduit.RemoteCommandsDbusInterfaceFactory.create(device.id()) : null
}
