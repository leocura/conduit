/**
 * SPDX-FileCopyrightText: 2013 Albert Vaca <albertvaka@gmail.com>
 *
 * SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
 */

#ifndef CONDUITPLUGIN_H
#define CONDUITPLUGIN_H

#include <QObject>
#include <QVariantList>

#include "device.h"
#include "conduitcore_export.h"
#include "conduitpluginconfig.h"
#include "networkpacket.h"

struct ConduitPluginPrivate;

class CONDUITCORE_EXPORT ConduitPlugin : public QObject
{
    Q_OBJECT

public:
    ConduitPlugin(QObject *parent, const QVariantList &args);
    ~ConduitPlugin() override;

    const Device *device();
    Device const *device() const;

    bool sendPacket(NetworkPacket &np) const;

    ConduitPluginConfig *config() const;

    virtual QString dbusPath() const;

    QString iconName() const;

    /**
     * Returns true if it has handled the packet in some way
     * device.sendPacket can be used to send an answer back to the device
     */
    virtual void receivePacket(const NetworkPacket &np);

    /**
     * This method will be called when a device is connected to this computer.
     * The plugin could be loaded already, but there is no guarantee we will be able to reach the device until this is called.
     */
    virtual void connected()
    {
    }

private:
    const std::unique_ptr<ConduitPluginPrivate> d;
};

#endif
