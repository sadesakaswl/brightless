#include <AppKit/AppKit.h>

bool reopenFromDockForTest()
{
    auto *app = NSApplication.sharedApplication;
    auto delegate = app.delegate;
    if (![delegate respondsToSelector:@selector(applicationShouldHandleReopen:hasVisibleWindows:)]) return false;
    return [delegate applicationShouldHandleReopen:app hasVisibleWindows:NO];
}

void postMacWakeForTest(bool displayOnly)
{
    auto *center = NSWorkspace.sharedWorkspace.notificationCenter;
    [center postNotificationName:displayOnly ? NSWorkspaceScreensDidWakeNotification : NSWorkspaceDidWakeNotification
                         object:nil];
}

void postMacDisplaySleepForTest()
{
    [NSWorkspace.sharedWorkspace.notificationCenter postNotificationName:NSWorkspaceScreensDidSleepNotification
                                                                  object:nil];
}
