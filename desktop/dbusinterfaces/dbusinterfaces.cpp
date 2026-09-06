/**
 * SPDX-FileCopyrightText: 2013 Albert Vaca <albertvaka@gmail.com>
 *
 * SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
 */

#include "dbusinterfaces.h"

QString DaemonDbusInterface::activatedService()
{
    static const QString service = QStringLiteral("io.github.leocura.conduit");

    auto reply = QDBusConnection::sessionBus().interface()->startService(service);
    if (!reply.isValid()) {
        qWarning() << "error activating kdeconnectd:" << reply.error();
    }

    return service;
}

DaemonDbusInterface::DaemonDbusInterface(QObject *parent)
    : IoGithubLeocuraConduitDaemonInterface(DaemonDbusInterface::activatedService(), QStringLiteral("/modules/conduit"), QDBusConnection::sessionBus(), parent)
{
    connect(this, &IoGithubLeocuraConduitDaemonInterface::customDevicesChanged, this, &DaemonDbusInterface::customDevicesChangedProxy);
}

DeviceDbusInterface::DeviceDbusInterface(const QString &id, QObject *parent)
    : IoGithubLeocuraConduitDeviceInterface(DaemonDbusInterface::activatedService(),
                                            QStringLiteral("/modules/conduit/devices/") + id,
                                            QDBusConnection::sessionBus(),
                                            parent)
    , m_id(id)
{
    connect(this, &IoGithubLeocuraConduitDeviceInterface::pairStateChanged, this, &DeviceDbusInterface::pairStateChangedProxy);
    connect(this, &IoGithubLeocuraConduitDeviceInterface::reachableChanged, this, &DeviceDbusInterface::reachableChangedProxy);
    connect(this, &IoGithubLeocuraConduitDeviceInterface::linksChanged, this, &DeviceDbusInterface::linksChangedProxy);
    connect(this, &IoGithubLeocuraConduitDeviceInterface::nameChanged, this, &DeviceDbusInterface::nameChangedProxy);
    connect(this, &IoGithubLeocuraConduitDeviceInterface::typeChanged, this, &DeviceDbusInterface::typeChangedProxy);
    connect(this, &IoGithubLeocuraConduitDeviceInterface::statusIconNameChanged, this, &DeviceDbusInterface::statusIconNameChangedProxy);
    connect(this, &IoGithubLeocuraConduitDeviceInterface::pluginsChanged, this, &DeviceDbusInterface::pluginsChangedProxy);
}

QString DeviceDbusInterface::id() const
{
    return m_id;
}

void DeviceDbusInterface::pluginCall(const QString &plugin, const QString &method)
{
    QDBusMessage msg = QDBusMessage::createMethodCall(QStringLiteral("io.github.leocura.conduit"),
                                                      QStringLiteral("/modules/conduit/devices/") + id() + QStringLiteral("/") + plugin,
                                                      QStringLiteral("io.github.leocura.conduit.device.") + plugin,
                                                      method);
    QDBusConnection::sessionBus().asyncCall(msg);
}

BatteryDbusInterface::BatteryDbusInterface(const QString &id, QObject *parent)
    : IoGithubLeocuraConduitDeviceBatteryInterface(DaemonDbusInterface::activatedService(),
                                                   QLatin1String("/modules/conduit/devices/%1/battery").arg(id),
                                                   QDBusConnection::sessionBus(),
                                                   parent)
{
    connect(this, &IoGithubLeocuraConduitDeviceBatteryInterface::refreshed, this, &BatteryDbusInterface::refreshedProxy);
}

ConnectivityReportDbusInterface::ConnectivityReportDbusInterface(const QString &id, QObject *parent)
    : IoGithubLeocuraConduitDeviceConnectivity_reportInterface(DaemonDbusInterface::activatedService(),
                                                               QLatin1String("/modules/conduit/devices/%1/connectivity_report").arg(id),
                                                               QDBusConnection::sessionBus(),
                                                               parent)
{
    connect(this, &IoGithubLeocuraConduitDeviceConnectivity_reportInterface::refreshed, this, &ConnectivityReportDbusInterface::refreshedProxy);
}

DeviceNotificationsDbusInterface::DeviceNotificationsDbusInterface(const QString &id, QObject *parent)
    : IoGithubLeocuraConduitDeviceNotificationsInterface(DaemonDbusInterface::activatedService(),
                                                         QLatin1String("/modules/conduit/devices/%1/notifications").arg(id),
                                                         QDBusConnection::sessionBus(),
                                                         parent)
{
}

NotificationDbusInterface::NotificationDbusInterface(const QString &deviceId, const QString &notificationId, QObject *parent)
    : IoGithubLeocuraConduitDeviceNotificationsNotificationInterface(DaemonDbusInterface::activatedService(),
                                                                     QLatin1String("/modules/conduit/devices/%1/notifications/").arg(deviceId) + notificationId,
                                                                     QDBusConnection::sessionBus(),
                                                                     parent)
    , id(notificationId)
{
}

DeviceConversationsDbusInterface::DeviceConversationsDbusInterface(const QString &deviceId, QObject *parent)
    : IoGithubLeocuraConduitDeviceConversationsInterface(DaemonDbusInterface::activatedService(),
                                                         QStringLiteral("/modules/conduit/devices/") + deviceId,
                                                         QDBusConnection::sessionBus(),
                                                         parent)
{
}

SftpDbusInterface::SftpDbusInterface(const QString &id, QObject *parent)
    : IoGithubLeocuraConduitDeviceSftpInterface(DaemonDbusInterface::activatedService(),
                                                QLatin1String("/modules/conduit/devices/%1/sftp").arg(id),
                                                QDBusConnection::sessionBus(),
                                                parent)
{
}

MprisDbusInterface::MprisDbusInterface(const QString &id, QObject *parent)
    : IoGithubLeocuraConduitDeviceMprisremoteInterface(DaemonDbusInterface::activatedService(),
                                                       QLatin1String("/modules/conduit/devices/%1/mprisremote").arg(id),
                                                       QDBusConnection::sessionBus(),
                                                       parent)
{
    connect(this, &IoGithubLeocuraConduitDeviceMprisremoteInterface::propertiesChanged, this, &MprisDbusInterface::propertiesChangedProxy);
}

RemoteControlDbusInterface::RemoteControlDbusInterface(const QString &id, QObject *parent)
    : IoGithubLeocuraConduitDeviceRemotecontrolInterface(DaemonDbusInterface::activatedService(),
                                                         QLatin1String("/modules/conduit/devices/%1/remotecontrol").arg(id),
                                                         QDBusConnection::sessionBus(),
                                                         parent)
{
}

LockDeviceDbusInterface::LockDeviceDbusInterface(const QString &id, QObject *parent)
    : IoGithubLeocuraConduitDeviceLockdeviceInterface(DaemonDbusInterface::activatedService(),
                                                      QLatin1String("/modules/conduit/devices/%1/lockdevice").arg(id),
                                                      QDBusConnection::sessionBus(),
                                                      parent)
{
    connect(this, &IoGithubLeocuraConduitDeviceLockdeviceInterface::lockedChanged, this, &LockDeviceDbusInterface::lockedChangedProxy);
    Q_ASSERT(isValid());
}

FindMyPhoneDeviceDbusInterface::FindMyPhoneDeviceDbusInterface(const QString &deviceId, QObject *parent)
    : IoGithubLeocuraConduitDeviceFindmyphoneInterface(DaemonDbusInterface::activatedService(),
                                                       QLatin1String("/modules/conduit/devices/%1/findmyphone").arg(deviceId),
                                                       QDBusConnection::sessionBus(),
                                                       parent)
{
}

RemoteCommandsDbusInterface::RemoteCommandsDbusInterface(const QString &deviceId, QObject *parent)
    : IoGithubLeocuraConduitDeviceRemotecommandsInterface(DaemonDbusInterface::activatedService(),
                                                          QLatin1String("/modules/conduit/devices/%1/remotecommands").arg(deviceId),
                                                          QDBusConnection::sessionBus(),
                                                          parent)
{
}

RemoteKeyboardDbusInterface::RemoteKeyboardDbusInterface(const QString &deviceId, QObject *parent)
    : IoGithubLeocuraConduitDeviceRemotekeyboardInterface(DaemonDbusInterface::activatedService(),
                                                          QLatin1String("/modules/conduit/devices/%1/remotekeyboard").arg(deviceId),
                                                          QDBusConnection::sessionBus(),
                                                          parent)
{
    connect(this, &IoGithubLeocuraConduitDeviceRemotekeyboardInterface::remoteStateChanged, this, &RemoteKeyboardDbusInterface::remoteStateChangedProxy);
}

SmsDbusInterface::SmsDbusInterface(const QString &deviceId, QObject *parent)
    : IoGithubLeocuraConduitDeviceSmsInterface(DaemonDbusInterface::activatedService(),
                                               QLatin1String("/modules/conduit/devices/%1/sms").arg(deviceId),
                                               QDBusConnection::sessionBus(),
                                               parent)
{
}

ShareDbusInterface::ShareDbusInterface(const QString &deviceId, QObject *parent)
    : IoGithubLeocuraConduitDeviceShareInterface(DaemonDbusInterface::activatedService(),
                                                 QLatin1String("/modules/conduit/devices/%1/share").arg(deviceId),
                                                 QDBusConnection::sessionBus(),
                                                 parent)
{
}

RemoteSystemVolumeDbusInterface::RemoteSystemVolumeDbusInterface(const QString &deviceId, QObject *parent)
    : IoGithubLeocuraConduitDeviceRemotesystemvolumeInterface(DaemonDbusInterface::activatedService(),
                                                              QLatin1String("/modules/conduit/devices/%1/remotesystemvolume").arg(deviceId),
                                                              QDBusConnection::sessionBus(),
                                                              parent)
{
    connect(this, &IoGithubLeocuraConduitDeviceRemotesystemvolumeInterface::sinksChanged, this, &RemoteSystemVolumeDbusInterface::sinksChangedProxy);
}

AudioStreamDbusInterface::AudioStreamDbusInterface(const QString &deviceId, QObject *parent)
    : IoGithubLeocuraConduitDeviceAudiostreamInterface(DaemonDbusInterface::activatedService(),
                                                       QLatin1String("/modules/conduit/devices/%1/audiostream").arg(deviceId),
                                                       QDBusConnection::sessionBus(),
                                                       parent)
    , m_deviceId(deviceId)
{
    connect(this, &IoGithubLeocuraConduitDeviceAudiostreamInterface::sessionsChanged, this, &AudioStreamDbusInterface::sessionsChangedProxy);
}

VirtualmonitorDbusInterface::VirtualmonitorDbusInterface(const QString &deviceId, QObject *parent)
    : IoGithubLeocuraConduitDeviceVirtualmonitorInterface(DaemonDbusInterface::activatedService(),
                                                          QLatin1String("/modules/conduit/devices/%1/virtualmonitor").arg(deviceId),
                                                          QDBusConnection::sessionBus(),
                                                          parent)
{
    connect(this, &IoGithubLeocuraConduitDeviceVirtualmonitorInterface::activeChanged, this, &VirtualmonitorDbusInterface::activeChanged);
}

ClipboardDbusInterface::ClipboardDbusInterface(const QString &deviceId, QObject *parent)
    : IoGithubLeocuraConduitDeviceClipboardInterface(DaemonDbusInterface::activatedService(),
                                                     QLatin1String("/modules/conduit/devices/%1/clipboard").arg(deviceId),
                                                     QDBusConnection::sessionBus(),
                                                     parent)
{
    connect(this, &IoGithubLeocuraConduitDeviceClipboardInterface::autoShareDisabledChanged, this, &ClipboardDbusInterface::autoShareDisabledChangedProxy);
}

#include "moc_dbusinterfaces.cpp"
