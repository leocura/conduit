/*
 * SPDX-FileCopyrightText: 2020 Weixuan XIAO <veyx.shaw@gmail.com>
 *
 * SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
 */

#import <Foundation/Foundation.h>
#import <AppKit/AppKit.h>

#include <QFile>
#include <QProcess>
#include <QApplication>

@interface ConduitSendFileService : NSObject
- (void)sendViaConduit:(NSPasteboard *)pboard userData:(NSString *)userData error:(NSString **)error;
@end

static ConduitSendFileService *sendFileService = nil;

static void cleanup_service()
{
    if (sendFileService != nil)
        [sendFileService release];

    sendFileService = nil;
}

void registerServices() {
    NSLog(@"Registering Conduit Send File Service");
    ConduitSendFileService *sendFileService = [[ConduitSendFileService alloc] init]; 
    qAddPostRoutine(cleanup_service);   // Remove after quit

    NSRegisterServicesProvider(sendFileService, @"SendViaConduit");

    NSLog(@"Conduit Send File Service registered");
}

@implementation ConduitSendFileService

- (void)sendViaConduit:(NSPasteboard *)pboard userData:(NSString *)userData error:(NSString **)error {
    Q_UNUSED(userData);
    Q_UNUSED(error);

    NSAlert *alert = nil;
    // NSPasteboardTypeFileURL is first introduced in macOS 13, avoid to use it now
    NSArray *filePathArray = [pboard propertyListForType:NSFilenamesPboardType];
    for (NSString *path in filePathArray) {
        BOOL isDirectory = NO;
        if ([[NSFileManager defaultManager] fileExistsAtPath:path isDirectory:&isDirectory]) {
            if (!isDirectory) {
                if (QFile::exists(QCoreApplication::applicationDirPath() + QStringLiteral("/conduit-handler"))) {
                    QProcess conduit_handler;
                    conduit_handler.setProgram(QCoreApplication::applicationDirPath() + QStringLiteral("/conduit-handler"));
                    conduit_handler.setArguments({QString::fromNSString(path)});
                    conduit_handler.startDetached();
                } else {
                    alert = [[NSAlert alloc] init];
                    [alert setInformativeText:@"Cannot find conduit-handler"];
                }
            } else {
                alert = [[NSAlert alloc] init];
                [alert setInformativeText:@"Cannot share a directory"];
            }
        }
        break;  // Now we only support single file sharing
    }

    if ([filePathArray count] < 1) {
        alert = [[NSAlert alloc] init];
        [alert setInformativeText:@"Cannot share selected item"];
    }

    if (alert) {
        [alert setMessageText:@"Share file failed"];
        [alert addButtonWithTitle:@"OK"];
        [alert setAlertStyle:NSAlertStyleCritical];
        [alert runModal];
        [alert release];
    }
}

@end