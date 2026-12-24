/*
 * SPDX-FileCopyrightText: 2026 Conduit contributors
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

    readonly property string networkType: connectivity?.cellularNetworkType ?? i18nd("conduit-app", "Unknown")
    readonly property int signalStrength: connectivity?.cellularNetworkStrength ?? -1
    readonly property string iconName: connectivity?.iconName ?? "network-mobile-off"

    readonly property string displayString: {
        if (signalStrength < 0 || connectivity === null) {
            return i18nd("conduit-app", "Mobile Network: No signal");
        } else {
            return i18nd("conduit-app", "Mobile Network: %1", networkType);
        }
    }

    readonly property Conduit.PluginChecker pluginChecker: Conduit.PluginChecker {
        id: checker
        pluginName: "connectivity_report"
        device: root.device
    }

    property Conduit.ConnectivityReportDbusInterface connectivity

    onAvailableChanged: {
        if (available && device) {
            connectivity = Conduit.DeviceConnectivityReportDbusInterfaceFactory.create(device.id());
        } else {
            connectivity = null;
        }
    }
}
