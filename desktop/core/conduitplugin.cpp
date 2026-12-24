/**
 * SPDX-FileCopyrightText: 2013 Albert Vaca <albertvaka@gmail.com>
 *
 * SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
 */

#include "conduitplugin.h"

#include "core_debug.h"

struct ConduitPluginPrivate {
    Device *m_device;
    QString m_pluginName;
    QSet<QString> m_outgoingCapabilties;
    ConduitPluginConfig *m_config = nullptr;
    QString iconName;
};

ConduitPlugin::ConduitPlugin(QObject *parent, const QVariantList &args)
    : QObject(parent)
    , d(new ConduitPluginPrivate)
{
    Q_ASSERT(args.length() == 4);
    d->m_device = qvariant_cast<Device *>(args.at(0));
    d->m_pluginName = args.at(1).toString();

    const QStringList cap = args.at(2).toStringList();
    d->m_outgoingCapabilties = QSet(cap.begin(), cap.end());
    d->iconName = args.at(3).toString();
}

ConduitPluginConfig *ConduitPlugin::config() const
{
    // Create on demand, because not every plugin will use it
    if (!d->m_config) {
        d->m_config = new ConduitPluginConfig(d->m_device->id(), d->m_pluginName);
    }
    return d->m_config;
}

ConduitPlugin::~ConduitPlugin()
{
    delete d->m_config;
}

const Device *ConduitPlugin::device()
{
    return d->m_device;
}

Device const *ConduitPlugin::device() const
{
    return d->m_device;
}

bool ConduitPlugin::sendPacket(NetworkPacket &np) const
{
    if (!d->m_outgoingCapabilties.contains(np.type())) {
        qCWarning(CONDUIT_CORE) << metaObject()->className() << "tried to send an unsupported packet type" << np.type()
                                   << ". Supported:" << d->m_outgoingCapabilties;
        return false;
    }
    //     qCWarning(CONDUIT_CORE) << metaObject()->className() << "sends" << np.type() << ". Supported:" << d->mOutgoingTypes;
    return d->m_device->sendPacket(np);
}

QString ConduitPlugin::dbusPath() const
{
    return {};
}

void ConduitPlugin::receivePacket(const NetworkPacket &np)
{
    qCWarning(CONDUIT_CORE) << metaObject()->className() << "received a packet of type" << np.type() << "but doesn't implement receivePacket";
}
QString ConduitPlugin::iconName() const
{
    return d->iconName;
}

#include "moc_conduitplugin.cpp"
