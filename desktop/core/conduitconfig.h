/**
 * SPDX-FileCopyrightText: 2015 Albert Vaca <albertvaka@gmail.com>
 *
 * SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
 */

#ifndef CONDUITCONFIG_H
#define CONDUITCONFIG_H

#include <QDir>
#include <QSslKey>

#include "deviceinfo.h"
#include "conduitcore_export.h"

class QSslCertificate;

class CONDUITCORE_EXPORT ConduitConfig
{
public:
    static ConduitConfig &instance();

    /*
     * Our own info
     */

    QString deviceId();
    QString name();
    DeviceType deviceType();
    QSslKey privateKey();
    QSslCertificate certificate();
    DeviceInfo deviceInfo();
    QSsl::KeyAlgorithm privateKeyAlgorithm();
    QString privateKeyPath();
    QString certificatePath();

    void setName(const QString &name);
    void setDisabledLinkProviders(const QStringList disabledProviders);
    QStringList disabledLinkProviders() const;

    /*
     * Trusted devices
     */

    QStringList trustedDevices(); // list of ids
    void removeTrustedDevice(const QString &id);
    void addTrustedDevice(const DeviceInfo &deviceInfo);
    void updateTrustedDeviceInfo(const DeviceInfo &deviceInfo);
    DeviceInfo getTrustedDevice(const QString &id);
    QSslCertificate getTrustedDeviceCertificate(const QString &id);
    int getTrustedDeviceProtocolVersion(const QString &id);

    void setDeviceProperty(const QString &deviceId, const QString &name, const QString &value);
    QString getDeviceProperty(const QString &deviceId, const QString &name, const QString &defaultValue = QString());

    // Custom devices
    void setCustomDevices(const QStringList &addresses);
    QStringList customDevices() const;

    /*
     * Paths for config files, there is no guarantee the directories already exist
     */
    QDir baseConfigDir();
    QDir deviceConfigDir(const QString &deviceId);
    QDir pluginConfigDir(const QString &deviceId, const QString &pluginName); // Used by ConduitPluginConfig

private:
    ConduitConfig();

    void loadOrGeneratePrivateKeyAndCertificate(const QString &keyPath, const QString &certPath);
    bool loadPrivateKey(const QString &path);
    bool loadCertificate(const QString &path);
    void generatePrivateKey(const QString &path);
    void generateCertificate(const QString &path);

    void removeAllTrustedDevices();

    struct ConduitConfigPrivate *d;
};

#endif
