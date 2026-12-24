/**
 * SPDX-FileCopyrightText: 2014 Samoilenko Yuri <kinnalru@gmail.com>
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
        pluginName: "sftp"
        device: root.device
    }

    property Conduit.SftpDbusInterface sftp

    function browse(): void {
        if (sftp) {
            sftp.startBrowsing();
        }
    }

    onAvailableChanged: {
        if (available) {
            sftp = Conduit.SftpDbusInterfaceFactory.create(device.id());
        } else {
            sftp = null;
        }
    }
}
