/**
 * SPDX-FileCopyrightText: 2014 Samoilenko Yuri <kinnalru@gmail.com>
 * SPDX-FileCopyrightText: 2016 David Kahles <david.kahles96@gmail.com>
 * SPDX-FileCopyrightText: 2024 ivan tkachenko <me@ratijas.tk>
 *
 * SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
 */

pragma ComponentBehavior: Bound

import QtQml

import io.github.leocura.conduit as Conduit

QtObject {
    id: root

    property Conduit.DeviceDbusInterface device
    property string pluginName
    property bool available
    property string iconName

    readonly property Connections connection: Connections {
        id: conn

        target: root.device

        function onPluginsChanged(): void {
            root.pluginsChanged();
        }
    }

    Component.onCompleted: {
        pluginsChanged();
    }

    readonly property Conduit.DBusAsyncResponse __availableResponse: Conduit.DBusAsyncResponse {
        id: availableResponse

        autoDelete: false

        onSuccess: result => {
            root.available = result;
        }

        onError: message => {
            root.available = false;
        }
    }

    function pluginsChanged(): void {
        if (device) {
            availableResponse.setPendingCall(device.hasPlugin("conduit_" + pluginName));
            iconResponse.setPendingCall(device.pluginIconName("conduit_" + pluginName));
        }
    }

    readonly property Conduit.DBusAsyncResponse __iconResponse: Conduit.DBusAsyncResponse {
        id: iconResponse

        autoDelete: false

        onSuccess: result => {
            root.iconName = result;
        }

        onError: message => {
            root.iconName = "";
        }
    }
}
