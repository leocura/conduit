/**
 * SPDX-FileCopyrightText: 2015 Albert Vaca <albertvaka@gmail.com>
 *
 * SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
 */

#include "conduitpluginconfig.h"

#include <QDBusConnection>
#include <QDBusMessage>
#include <QDebug>
#include <QDir>
#include <QSettings>

#include "dbushelper.h"
#include "conduitconfig.h"

struct ConduitPluginConfigPrivate {
    QDir m_configDir;
    QSettings *m_config;
    QDBusMessage m_signal;
};

ConduitPluginConfig::ConduitPluginConfig(QObject *parent)
    : QObject(parent)
    , d(new ConduitPluginConfigPrivate())
{
}

ConduitPluginConfig::ConduitPluginConfig(const QString &deviceId, const QString &pluginName, QObject *parent)
    : QObject(parent)
    , d(new ConduitPluginConfigPrivate())
    , m_deviceId(deviceId)
    , m_pluginName(pluginName)
{
    d->m_configDir = ConduitConfig::instance().pluginConfigDir(deviceId, pluginName);
    QDir().mkpath(d->m_configDir.path());

    d->m_config = new QSettings(d->m_configDir.absoluteFilePath(QStringLiteral("config")), QSettings::IniFormat);

    d->m_signal = QDBusMessage::createSignal(QStringLiteral("/conduit/") + deviceId + QStringLiteral("/") + pluginName,
                                             QStringLiteral("io.github.leocura.conduit.config"),
                                             QStringLiteral("configChanged"));
    QDBusConnection::sessionBus().connect(QLatin1String(""),
                                          QStringLiteral("/conduit/") + deviceId + QStringLiteral("/") + pluginName,
                                          QStringLiteral("io.github.leocura.conduit.config"),
                                          QStringLiteral("configChanged"),
                                          this,
                                          SLOT(slotConfigChanged()));
}

ConduitPluginConfig::~ConduitPluginConfig()
{
    delete d->m_config;
}

QString ConduitPluginConfig::getString(const QString &key, const QString &defaultValue)
{
    if (!d->m_config) {
        loadConfig();
    }

    d->m_config->sync();
    return d->m_config->value(key, defaultValue).toString();
}

bool ConduitPluginConfig::getBool(const QString &key, const bool defaultValue)
{
    if (!d->m_config) {
        loadConfig();
    }

    d->m_config->sync();
    return d->m_config->value(key, defaultValue).toBool();
}

int ConduitPluginConfig::getInt(const QString &key, const int defaultValue)
{
    if (!d->m_config) {
        loadConfig();
    }

    d->m_config->sync();
    return d->m_config->value(key, defaultValue).toInt();
}

QByteArray ConduitPluginConfig::getByteArray(const QString &key, const QByteArray defaultValue)
{
    if (!d->m_config) {
        loadConfig();
    }

    d->m_config->sync();
    return d->m_config->value(key, defaultValue).toByteArray();
}

QVariantList ConduitPluginConfig::getList(const QString &key, const QVariantList &defaultValue)
{
    QVariantList list;
    d->m_config->sync(); // note: need sync() to get recent changes signalled from other process
    int size = d->m_config->beginReadArray(key);
    if (size < 1) {
        d->m_config->endArray();
        return defaultValue;
    }
    for (int i = 0; i < size; ++i) {
        d->m_config->setArrayIndex(i);
        list << d->m_config->value(QStringLiteral("value"));
    }
    d->m_config->endArray();
    return list;
}

void ConduitPluginConfig::set(const QString &key, const QVariant &value)
{
    d->m_config->setValue(key, value);
    d->m_config->sync();
    QDBusConnection::sessionBus().send(d->m_signal);
}

void ConduitPluginConfig::setList(const QString &key, const QVariantList &list)
{
    d->m_config->beginWriteArray(key);
    for (int i = 0; i < list.size(); ++i) {
        d->m_config->setArrayIndex(i);
        d->m_config->setValue(QStringLiteral("value"), list.at(i));
    }
    d->m_config->endArray();
    d->m_config->sync();
    QDBusConnection::sessionBus().send(d->m_signal);
}

void ConduitPluginConfig::slotConfigChanged()
{
    Q_EMIT configChanged();
}

void ConduitPluginConfig::setDeviceId(const QString &deviceId)
{
    if (deviceId != m_deviceId) {
        m_deviceId = deviceId;
    }

    if (!m_deviceId.isEmpty() && !m_pluginName.isEmpty()) {
        loadConfig();
    }

    Q_EMIT deviceIdChanged(deviceId);
}

QString ConduitPluginConfig::deviceId()
{
    return m_deviceId;
}

void ConduitPluginConfig::setPluginName(const QString &pluginName)
{
    if (pluginName != m_pluginName) {
        m_pluginName = pluginName;
    }

    if (!m_deviceId.isEmpty() && !m_pluginName.isEmpty()) {
        loadConfig();
    }
}

QString ConduitPluginConfig::pluginName()
{
    return m_pluginName;
}

void ConduitPluginConfig::loadConfig()
{
    d->m_configDir = ConduitConfig::instance().pluginConfigDir(m_deviceId, m_pluginName);
    QDir().mkpath(d->m_configDir.path());

    d->m_config = new QSettings(d->m_configDir.absoluteFilePath(QStringLiteral("config")), QSettings::IniFormat);

    d->m_signal = QDBusMessage::createSignal(QStringLiteral("/conduit/") + m_deviceId + QStringLiteral("/") + m_pluginName,
                                             QStringLiteral("io.github.leocura.conduit.config"),
                                             QStringLiteral("configChanged"));
    QDBusConnection::sessionBus().connect(QLatin1String(""),
                                          QStringLiteral("/conduit/") + m_deviceId + QStringLiteral("/") + m_pluginName,
                                          QStringLiteral("io.github.leocura.conduit.config"),
                                          QStringLiteral("configChanged"),
                                          this,
                                          SLOT(slotConfigChanged()));
    Q_EMIT configChanged();
}

#include "moc_conduitpluginconfig.cpp"
