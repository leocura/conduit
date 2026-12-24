/*
 * SPDX-FileCopyrightText: 2019 Weixuan XIAO <veyx.shaw@gmail.com>
 *
 * SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
 */

#include "indicatorhelper.h"

#include <KLocalizedString>
#include <QApplication>
#include <QDebug>
#include <QFile>
#include <QIcon>
#include <QMessageBox>
#include <QProcess>
#include <QStandardPaths>
#include <QThread>

#include "serviceregister_mac.h"
#include <dbushelper.h>
#include <conduitconfig.h>

IndicatorHelper::IndicatorHelper()
{
    registerServices();
}

IndicatorHelper::~IndicatorHelper()
{
}

void IndicatorHelper::iconPathHook()
{
    const QString iconPath = QStandardPaths::locate(QStandardPaths::AppDataLocation, QStringLiteral("conduit-icons"), QStandardPaths::LocateDirectory);
    if (!iconPath.isNull()) {
        QStringList themeSearchPaths = QIcon::themeSearchPaths();
        themeSearchPaths << iconPath;
        QIcon::setThemeSearchPaths(themeSearchPaths);
    }
}

int IndicatorHelper::startDaemon()
{
    int dbusStatus = DBusHelper::startDBusDaemon();
    if (dbusStatus) {
        QMessageBox::critical(nullptr,
                              i18n("Conduit"),
                              i18n("Cannot connect to DBus\n"
                                   "Conduit will quit"),
                              QMessageBox::Abort,
                              QMessageBox::Abort);
        QApplication::exit(dbusStatus);
    }

    // Start conduitd, the daemon will not duplicate when there is already one
    QString daemonPath = QCoreApplication::applicationDirPath() + QLatin1String("/conduitd");
    if (!QFile::exists(daemonPath)) {
        QMessageBox::critical(nullptr, i18n("Conduit"), i18n("Cannot find conduitd"), QMessageBox::Abort, QMessageBox::Abort);
        QApplication::exit(-10);
    }
    QProcess::startDetached(daemonPath);
    return 0;
}

void IndicatorHelper::systrayIconHook(KStatusNotifierItem &systray)
{
    QString iconPathInBundle = QStringLiteral("conduit-icons/hicolor/scalable/apps/conduitindicator.svg");
    QString iconPath = QStandardPaths::locate(QStandardPaths::AppLocalDataLocation, iconPathInBundle);
    QIcon icon(iconPath);
    icon.setIsMask(true); // Make icon adapt to menu bar color
    systray.setIconByPixmap(icon);
}
