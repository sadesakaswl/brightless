#include "lifecycle.h"
#include "brightlesscontroller.h"
#include <AppKit/AppKit.h>
#include <QGuiApplication>
#include <QTimer>
#include <QWindow>
#include <utility>

namespace brightless::macos {
void watchDisplayWake(BrightlessController &controller)
{
    auto *timer = new QTimer(&controller);
    timer->setSingleShot(true);
    // DDC can become usable after macOS reports wake, even with no change in display IDs.
    timer->setInterval(3000);
    QObject::connect(timer, &QTimer::timeout, &controller, &BrightlessController::refreshAfterDisplayWake);

    auto *center = NSWorkspace.sharedWorkspace.notificationCenter;
    const auto observe = [&](NSNotificationName name, void (^callback)(NSNotification *)) {
        id token = [center addObserverForName:name object:nil queue:NSOperationQueue.mainQueue usingBlock:callback];
        QObject::connect(&controller, &QObject::destroyed, [center, token] { [center removeObserver:token]; });
    };
    void (^wake)(NSNotification *) = ^(NSNotification *) { timer->start(); };
    void (^sleep)(NSNotification *) = ^(NSNotification *) { timer->stop(); };
    observe(NSWorkspaceDidWakeNotification, wake);
    observe(NSWorkspaceScreensDidWakeNotification, wake);
    observe(NSWorkspaceWillSleepNotification, sleep);
    observe(NSWorkspaceScreensDidSleepNotification, sleep);
}

void watchDockReopen(QWindow &window, std::function<void()> activate)
{
    // Qt's Cocoa delegate sends an activation event for a Dock reopen even if already active.
    QObject::connect(qGuiApp, &QGuiApplication::applicationStateChanged, &window,
                     [&window, activate = std::move(activate)](Qt::ApplicationState state) {
        if (state == Qt::ApplicationActive && !window.isVisible()) activate();
    });
}
}
