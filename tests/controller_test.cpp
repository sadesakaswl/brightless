#include "brightlesscontroller.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSemaphore>
#include <QTemporaryDir>

#include "platform/ddcbackend.h"
#include "platform/battery.h"
#include <QElapsedTimer>
#include <QEventLoop>
#include <QThread>
#include <iostream>
#include <array>
#include <cstdlib>
#include <cstring>
#include <map>
#include <utility>

#include "desktopintegration.h"
#include <QApplication>
#include <QDebug>
#include <QSettings>
#ifdef Q_OS_WIN
#include <QAbstractEventDispatcher>
#include <qt_windows.h>

BOOL registerHotKeyForTest(HWND window, int id, UINT modifiers, UINT key)
{
    // Queued WM_HOTKEY messages bypass the OS's repeat filter.
    if (modifiers & MOD_NOREPEAT) {
        std::cerr << "Shortcut registration suppressed key repeat for ID " << id << '\n';
        std::exit(1);
    }
    return RegisterHotKey(window, id, modifiers, key);
}
#elif defined(Q_OS_MACOS)
#include "platform/macos/lifecycle.h"
#include <QIcon>
#include <QMenu>
#include <QPixmap>
#include <QTimer>
#include <QWindow>

bool reopenFromDockForTest();
void postMacWakeForTest(bool displayOnly);
void postMacDisplaySleepForTest();
#else
#include "global_shortcuts_service.h"
#endif

namespace {
int monitorIds[]{0, 1};
std::array<std::map<int, int>, 2> reads, writes;
// Optional maximum/current responses; a negative current simulates an unsupported VCP.
std::array<std::map<int, std::pair<int, int>>, 2> responses;
std::array<bool, 2> connectedMonitors{true, true};
QStringList osAvailableDevices;
int availabilityChecks = 0;
bool reverseMonitors = false;
bool failReads = false;
bool failWrites = false;
bool disconnectOnWrite = false;
QSemaphore writeStarted, finishWrite;
int scanDelay = 0;

void waitForDiscovery(BrightlessController &controller)
{
    QElapsedTimer timer;
    timer.start();
    while (controller.loading() && timer.elapsed() < 5000) {
        QCoreApplication::processEvents();
        QThread::msleep(1);
    }
    if (controller.loading()) {
        std::cerr << "Discovery timed out\n";
        std::exit(99);
    }
}

void initialize(BrightlessController &controller)
{
    controller.initialize();
    waitForDiscovery(controller);
}
}

namespace brightless::ddc {
QStringList availableDevices()
{
    ++availabilityChecks;
    return osAvailableDevices;
}

std::vector<Device> enumerate(QString &)
{
    QThread::msleep(scanDelay);
    std::vector<Device> devices;
    for (int i = 0; i < 2; ++i) {
        const int index = reverseMonitors ? 1 - i : i;
        if (!connectedMonitors[index]) continue;
        devices.push_back({QStringLiteral("monitor-%1").arg(index), QStringLiteral("Same model"),
                           {&monitorIds[index], [](void *) {}}});
    }
    return devices;
}

Values read(const Device &device, const Codes &codes)
{
    const auto index = *static_cast<int *>(device.native.get());
    Values values;
    for (std::size_t i = 0; i < codes.size(); ++i) {
        ++reads[index][codes[i]];
        const auto [maximum, current] = responses[index].contains(codes[i])
            ? responses[index].at(codes[i]) : std::pair{100, 50};
        if (!failReads && current >= 0) {
            values[i] = Value{static_cast<std::uint16_t>(current), static_cast<std::uint16_t>(maximum)};
        }
    }
    return values;
}

WriteResult write(const Device &device, const Writes &values)
{
    const auto index = *static_cast<int *>(device.native.get());
    if (failWrites) return {QStringLiteral("Simulated write failure")};
    if (index == 0 && std::exchange(disconnectOnWrite, false)) {
        writeStarted.release();
        finishWrite.acquire();
        return {QStringLiteral("Simulated disconnect"), true};
    }
    for (const auto &[code, value] : values) {
        writes[index][code] = value;
    }
    return {};
}
}

namespace brightless::battery {
void readPercentage(QObject *, std::function<void(std::optional<int>)> completion)
{
    completion(std::nullopt);
}
}

void testTimings(const QString &settingsPath)
{
    const auto check = [](bool condition, const char *message) {
        if (!condition) {
            std::cerr << "Timing check failed: " << message << '\n';
            std::exit(58);
        }
    };
    responses = {};
    reverseMonitors = false;
    BrightlessController controller;
    controller.set_dynamic_contrast_enabled(false);
    controller.set_ddc_delay(0);
    initialize(controller);
    check(controller.timings().isEmpty(), "old settings must have no schedules");
    check(!controller.use12HourTime(), "old settings must default to 24-hour time");
    int formatChanges = 0;
    QObject::connect(&controller, &BrightlessController::timeFormatChanged, [&] { ++formatChanges; });
    controller.setUse12HourTime(true);
    controller.setUse12HourTime(true);
    check(BrightlessController().use12HourTime() && formatChanges == 1,
          "12-hour preference was not saved or notified correctly");
    controller.setUse12HourTime(false);
    check(!BrightlessController().use12HourTime() && formatChanges == 2,
          "24-hour preference was not saved or notified correctly");
    int changes = 0;
    QObject::connect(&controller, &BrightlessController::timingsChanged, [&] { ++changes; });
    controller.add_timing();
    check(!controller.timings()[0].toMap()["enabled"].toBool() && changes == 1,
          "new entries must be disabled and notify the UI");

    const auto time = QTime::currentTime().addSecs(3600);
    const QDateTime now(QDate(2000, 1, 1), QTime(time.hour(), time.minute()));
    QVariantMap entry{{"time", now.time().toString("HH:mm")}, {"monitor_id", "monitor-0"},
                      {"control", 0x10}, {"value", 80}, {"enabled", true}};
    for (const auto &invalid : std::array<std::pair<QString, QVariant>, 12>{{
             {"time", "24:00"}, {"time", "8:30"}, {"time", "12:60"}, {"time", "12:30:00"},
             {"monitor_id", 0}, {"enabled", "true"}, {"control", 0x99}, {"control", 16.5},
             {"value", -1}, {"value", 101}, {"value", 50.5}, {"value", "50"}}}) {
        auto bad = entry;
        bad[invalid.first] = invalid.second;
        check(!controller.update_timing(0, bad), "invalid entry accepted");
    }
    for (const auto &[control, value] : {std::pair{0x60, 2}, std::pair{0xd6, 0}, std::pair{0xd6, 6}}) {
        auto bad = entry;
        bad["control"] = control;
        bad["value"] = value;
        check(!controller.update_timing(0, bad), "invalid input/power value accepted");
    }
    check(!controller.update_timing(-1, entry) && !controller.update_timing(1, entry), "bad index accepted");
    check(controller.update_timing(0, entry), "valid entry rejected");
    const auto originalTimings = controller.timings();
    controller.setUse12HourTime(true);
    check(controller.timings() == originalTimings && BrightlessController().timings() == originalTimings,
          "changing the display format changed a scheduled time");
    controller.add_timing(); // This disabled entry must never run.
    writes = {};
    controller.runTimings(now.addSecs(-60));
    initialize(controller);
    check(writes[0].empty() && writes[1].empty(), "entry ran early or while disabled");
    controller.runTimings(now);
    initialize(controller);
    check(writes[0] == std::map<int, int>{{0x10, 80}} && writes[1].empty(), "wrong monitor/value");
    writes = {};
    controller.runTimings(now.addSecs(30));
    initialize(controller);
    check(writes[0].empty() && writes[1].empty(), "entry ran twice in the same minute");
    reverseMonitors = true;
    initialize(controller);
    controller.runTimings(now.addDays(1));
    initialize(controller);
    check(writes[0] == std::map<int, int>{{0x10, 80}} && writes[1].empty(),
          "entry must repeat daily and follow the device ID after reordering");

    controller.set_dynamic_contrast_enabled(true);
    controller.set_dynamic_contrast_global(false);
    controller.set_dynamic_contrast_per_monitor_ratio(false);
    controller.set_dynamic_contrast_ratio(0.5F);
    controller.set_monitor_dynamic_contrast_enabled(0, true); // monitor-1 after reordering
    controller.set_monitor_dynamic_contrast_enabled(1, false);
    entry["monitor_id"] = "";
    entry["value"] = 60;
    controller.update_timing(0, entry);
    writes = {};
    controller.runTimings(now.addDays(2));
    initialize(controller);
    check(writes[0] == std::map<int, int>{{0x10, 60}}
          && writes[1] == std::map<int, int>{{0x10, 60}, {0x12, 30}},
          "brightness must use each monitor's dynamic-contrast setting");

    entry["enabled"] = false;
    controller.update_timing(0, entry);
    responses[0] = {{0x12, {200, 50}}, {0xe0, {200, 50}}, {0x60, {0, 17}}, {0xd6, {0, 1}}};
    responses[1] = {{0x12, {0, -1}}, {0xe0, {0, -1}}, {0x60, {0, -1}}, {0xd6, {0, -1}}};
    controller.set_vcp_code(0x62, 0xe0);
    initialize(controller);
    for (const auto &[control, value] : {std::pair{0x12, 25}, std::pair{0x62, 75},
                                       std::pair{0xd6, 4}, std::pair{0x60, 18}}) {
        controller.add_timing();
        auto action = entry;
        action["control"] = control;
        action["value"] = value;
        action["enabled"] = true;
        check(controller.update_timing(controller.timings().size() - 1, action), "control entry rejected");
    }
    writes = {};
    controller.runTimings(now.addDays(3));
    initialize(controller);
    check(writes[0] == std::map<int, int>{{0x12, 50}, {0xe0, 150}, {0xd6, 4}, {0x60, 18}}
          && writes[1].empty(), "control support, VCP overrides or percent scaling ignored");

    for (int index = 0; index < controller.timings().size(); ++index) {
        auto action = controller.timings()[index].toMap();
        action["enabled"] = false;
        controller.update_timing(index, action);
    }
    entry["enabled"] = true;
    entry["monitor_id"] = "disconnected-monitor";
    controller.update_timing(0, entry);
    writes = {};
    controller.runTimings(now.addDays(4));
    initialize(controller);
    check(writes[0].empty() && writes[1].empty(), "missing monitor must not fall back to all monitors");
    entry["monitor_id"] = "";
    controller.update_timing(0, entry);
    controller.runTimings(now.addDays(5).addSecs(60));
    initialize(controller);
    check(writes[0].empty() && writes[1].empty(), "missed times must not run late");
    controller.initialize();
    controller.runTimings(now.addDays(6));
    initialize(controller);
    check(writes[0].empty() && writes[1].empty(), "entry ran during discovery");
    controller.runTimings(now.addDays(6));
    initialize(controller);
    check(!writes[0].empty() && !writes[1].empty(), "discovery must not consume the due entry");

    // Moving an already-fired entry to a later time must allow it to run today.
    const auto later = now.addDays(6).addSecs(60);
    entry["time"] = later.time().toString("HH:mm");
    controller.update_timing(0, entry);
    writes = {};
    controller.runTimings(later);
    initialize(controller);
    check(!writes[0].empty() && !writes[1].empty(), "edited time did not run on the same day");

    const auto saved = controller.timings();
    check(BrightlessController().timings() == saved, "entries were not persisted");
    controller.remove_timing(-1);
    controller.remove_timing(saved.size());
    check(controller.timings() == saved, "invalid removal changed entries");
    controller.remove_timing(0);
    check(controller.timings().size() == saved.size() - 1
          && BrightlessController().timings() == controller.timings(), "removal not saved");
    while (!controller.timings().isEmpty()) controller.remove_timing(0);
    check(BrightlessController().timings().isEmpty(), "removing the last entry was not saved");

    QJsonArray malformed{QJsonObject::fromVariantMap(entry), QJsonObject{{"time", "12:00"}},
                         QJsonObject{{"time", "24:00"}, {"monitor_id", ""}, {"enabled", true},
                                     {"control", 0xd6}, {"value", 4}}, "not an entry"};
    QFile file(settingsPath);
    check(file.open(QIODevice::WriteOnly | QIODevice::Truncate), "cannot write malformed fixture");
    file.write(QJsonDocument(QJsonObject{{"timings", malformed}, {"use_12_hour_time", "true"}}).toJson());
    file.close();
    auto migratedEntry = entry;
    migratedEntry.insert("trigger", "time");
    migratedEntry.insert("battery_percent", 20);
    migratedEntry.insert("battery_condition", "below");
    check(BrightlessController().timings() == QVariantList{migratedEntry},
          "legacy entry not migrated or invalid saved entries not discarded");
    check(!BrightlessController().use12HourTime(), "malformed time format preference accepted");
}

void testThemeMode(const QString &settingsPath)
{
    const auto check = [](bool condition, const char *message) {
        if (!condition) {
            std::cerr << "Theme preference check failed: " << message << '\n';
            std::exit(60);
        }
    };
    BrightlessController controller;
    check(controller.themeMode() == "auto", "existing settings must default to auto");
    int changes = 0;
    QObject::connect(&controller, &BrightlessController::themeModeChanged, [&] { ++changes; });
    for (const auto &mode : {"light", "dark", "amoled", "light_green", "dark_green",
                             "light_blue", "dark_blue", "purple", "red", "orange", "grey", "brown", "yellow", "auto"}) {
        controller.setThemeMode(QString::fromLatin1(mode));
        check(controller.themeMode() == mode && BrightlessController().themeMode() == mode,
              "theme mode was not persisted");
        controller.setThemeMode(QString::fromLatin1(mode));
    }
    controller.setThemeMode(QStringLiteral("invalid"));
    check(controller.themeMode() == "auto" && changes == 14, "invalid/redundant change notified");
    for (const auto &invalid : {QJsonValue("invalid"), QJsonValue(2), QJsonValue(true)}) {
        QFile file(settingsPath);
        check(file.open(QIODevice::ReadOnly), "cannot read settings fixture");
        auto settings = QJsonDocument::fromJson(file.readAll()).object();
        file.close();
        settings.insert("theme_mode", invalid);
        check(file.open(QIODevice::WriteOnly | QIODevice::Truncate), "cannot write settings fixture");
        file.write(QJsonDocument(settings).toJson());
        file.close();
        check(BrightlessController().themeMode() == "auto", "malformed theme mode accepted");
    }
    controller.setThemeMode(QStringLiteral("light"));
    controller.setThemeMode(QStringLiteral("auto"));
}

void testBatteryTimings()
{
    const auto check = [](bool condition, const char *message) {
        if (!condition) {
            std::cerr << "Battery schedule check failed: " << message << '\n';
            std::exit(59);
        }
    };
    responses = {};
    reverseMonitors = false;
    BrightlessController controller;
    while (!controller.timings().isEmpty()) controller.remove_timing(0);
    controller.set_dynamic_contrast_enabled(false);
    controller.set_ddc_delay(0);
    controller.add_timing();
    QVariantMap entry{{"trigger", "battery"}, {"battery_percent", 20},
                      {"battery_condition", "below"}, {"monitor_id", "monitor-0"},
                      {"control", 0x10}, {"value", 35}, {"enabled", true}};
    for (const auto &invalid : std::initializer_list<std::pair<QString, QVariant>>{
             {"trigger", "unknown"}, {"trigger", 1}, {"battery_percent", -1},
             {"battery_percent", 101}, {"battery_percent", 20.5}, {"battery_percent", "20"},
             {"battery_condition", "equal"}, {"battery_condition", 1}}) {
        auto bad = entry;
        bad[invalid.first] = invalid.second;
        check(!controller.update_timing(0, bad), "invalid trigger accepted");
    }
    for (const auto &key : {"battery_percent", "battery_condition"}) {
        auto bad = entry;
        bad.remove(key);
        check(!controller.update_timing(0, bad), "incomplete battery trigger accepted");
    }
    check(controller.update_timing(0, entry), "battery trigger rejected");
    entry = controller.timings()[0].toMap();
    check(BrightlessController().timings() == controller.timings(), "battery trigger not persisted");
    controller.runBatteryTimings(20); // No monitors must not consume this condition.
    initialize(controller);
    const auto run = [&](std::optional<int> percentage) {
        writes = {};
        controller.runBatteryTimings(percentage);
        initialize(controller); // Wait for the async fake DDC worker.
    };
    run(20);
    check(writes[0] == std::map<int, int>{{0x10, 35}} && writes[1].empty(),
          "first matching reading did not run at the inclusive threshold");
    run(19);
    check(writes[0].empty(), "condition repeatedly fired while true");
    run(std::nullopt);
    check(controller.batteryPercent() == -1 && writes[0].empty(), "unknown reading fired");
    run(19);
    check(writes[0].empty(), "unknown reading re-armed the trigger");
    run(101);
    check(controller.batteryPercent() == -1 && writes[0].empty(), "invalid reading accepted");
    run(21);
    check(writes[0].empty(), "nonmatching reading fired");
    run(18);
    check(writes[0] == std::map<int, int>{{0x10, 35}}, "crossing back did not re-arm");
    entry["value"] = 45;
    controller.update_timing(0, entry);
    run(18);
    check(writes[0].empty(), "editing an action re-armed the trigger");
    entry["enabled"] = false;
    controller.update_timing(0, entry);
    run(18);
    check(writes[0].empty(), "disabled trigger fired");
    entry["enabled"] = true;
    controller.update_timing(0, entry);
    controller.initialize();
    controller.runBatteryTimings(18);
    initialize(controller);
    check(writes[0].empty(), "trigger ran during discovery");
    run(18);
    check(writes[0] == std::map<int, int>{{0x10, 45}}, "enabling did not re-arm");
    entry["battery_condition"] = "above";
    entry["battery_percent"] = 80;
    entry["monitor_id"] = "";
    controller.update_timing(0, entry);
    run(79);
    check(writes[0].empty() && writes[1].empty(), "above trigger fired early");
    run(80);
    check(writes[0] == std::map<int, int>{{0x10, 45}} && writes[1] == writes[0],
          "above trigger did not apply to all monitors");
    run(90);
    check(writes[0].empty(), "above trigger repeatedly fired");
    entry["battery_percent"] = 100;
    controller.update_timing(0, entry);
    controller.add_timing();
    auto last = entry;
    last["value"] = 60;
    check(controller.update_timing(1, last), "second battery entry rejected");
    run(100);
    check(writes[0] == std::map<int, int>{{0x10, 60}} && writes[1] == writes[0],
          "threshold edit did not re-arm or list order was ignored");
    entry["trigger"] = "time";
    entry["time"] = "12:34";
    check(controller.update_timing(0, entry), "switch to time rejected");
    run(0);
    check(writes[0].empty(), "battery evaluation ran a time entry");
    writes = {};
    controller.runTimings(QDateTime(QDate(2000, 1, 1), QTime(12, 34)));
    initialize(controller);
    check(writes[0] == std::map<int, int>{{0x10, 45}}, "switched time trigger did not run");
    entry["trigger"] = "battery";
    entry["battery_condition"] = "below";
    entry["battery_percent"] = 0;
    check(controller.update_timing(0, entry), "zero threshold rejected");
    run(0);
    check(writes[0] == std::map<int, int>{{0x10, 45}}, "zero threshold did not run");
    check(BrightlessController().timings() == controller.timings(), "edited triggers not persisted");
    controller.set_dynamic_contrast_enabled(true);
    controller.set_dynamic_contrast_global(true);
    controller.set_dynamic_contrast_per_monitor_ratio(false);
    controller.set_dynamic_contrast_ratio(0.5F);
    run(1);
    run(0);
    check(writes[0] == std::map<int, int>{{0x10, 45}, {0x12, 23}} && writes[1] == writes[0],
          "battery brightness did not use dynamic contrast");
    controller.flushSettings();
    {
        BrightlessController restored;
        initialize(restored);
        writes = {};
        restored.runBatteryTimings(0);
        initialize(restored);
        check(writes[0] == std::map<int, int>{{0x10, 45}, {0x12, 23}},
              "matching condition did not fire after restart");
    }
    while (!controller.timings().isEmpty()) controller.remove_timing(0);
}

#ifndef Q_OS_MACOS
int runShortcutTests(int argc, char *argv[])
{
    QTemporaryDir config;
    if (!config.isValid()) return 1;
    qputenv("BRIGHTLESS_TEST_CONFIG", config.path().toUtf8());
    QApplication app(argc, argv);
    app.setOrganizationName(QStringLiteral("BrightlessTests"));
    app.setApplicationName(QStringLiteral("ShortcutTests"));
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, config.path());
    const auto check = [](bool condition, const auto &message) {
        if (!condition) {
            qCritical().noquote() << "Shortcut check failed:" << message;
            std::exit(1);
        }
    };
    const auto waitFor = [&](auto ready) {
        QElapsedTimer timer;
        timer.start();
        while (!ready() && timer.elapsed() < 5000) {
            app.processEvents();
            QThread::msleep(1);
        }
        return ready();
    };

#ifndef Q_OS_WIN
    auto bus = QDBusConnection::sessionBus();
    GlobalShortcutsService plasma;
    check(bus.registerService(QStringLiteral("org.kde.kglobalaccel")), "cannot register fake Plasma service");
    check(bus.registerVirtualObject(QStringLiteral("/"), &plasma, QDBusConnection::SubPath),
          "cannot register fake Plasma registry");
#endif
    for (auto &monitor : responses) monitor[0x60] = {0, 27};
    BrightlessController controller;
    controller.setHideTrayIcon(true);
    initialize(controller);
    check(controller.monitorCount() == 2, "fake monitors not discovered");
    const auto first = QStringLiteral("increase_brightness_dynamic_contrast");
    const auto second = QStringLiteral("decrease_brightness_dynamic_contrast");
    const auto binding = QStringLiteral("Ctrl+Alt+Shift+F11");
    QSettings settings;
    settings.setValue(QStringLiteral("shortcuts/") + first, binding);
    settings.setValue(QStringLiteral("shortcuts/enabled"), false);
    QList<QPair<QString, int>> osdEvents;
    DesktopIntegration desktop;
    desktop.attach(&controller);
    check(!desktop.shortcutsEnabled() && desktop.shortcutActions().size() == 7, "disabled initial state");
    check(!desktop.setShortcut(first, binding), "editing while disabled must be rejected");
    desktop.setShortcutsEnabled(true);
    check(desktop.shortcutsEnabled(), "enable switch failed");
#ifndef Q_OS_WIN
    check(desktop.shortcutError().isEmpty() && plasma.queries > 0, "Plasma registration or conflict check failed");
#endif
    check(desktop.keySequence(Qt::Key_F11, Qt::ControlModifier | Qt::AltModifier | Qt::ShiftModifier) == binding,
          "key recorder did not produce a portable combination");
    for (const auto &invalid : {QStringLiteral("Ctrl+K, Ctrl+C"), QStringLiteral("not-a-key"),
                               QStringLiteral("Ctrl+Shift")}) {
        check(!desktop.setShortcut(first, invalid) && !desktop.shortcutError().isEmpty(),
              "invalid combination was accepted");
    }
    check(!desktop.setShortcut(QStringLiteral("missing"), binding), "unknown action was accepted");
    check(!desktop.setShortcut(second, binding) && !desktop.shortcutError().isEmpty(),
          "duplicate assignment was accepted");
    check(settings.value(QStringLiteral("shortcuts/") + first).toString() == binding,
          "rejected edit overwrote the saved binding");
    check(desktop.shortcutActions().first().toMap().value(QStringLiteral("sequence")).toString() == binding,
          "rejected edit overwrote the action binding");

    QObject::connect(&desktop, &DesktopIntegration::osdRequested, &desktop,
        [&](const QString &kind, int percent) { osdEvents.append({kind, percent}); });
    const struct {
        const char *id;
        int (BrightlessController::*value)(int) const;
        int tap, hold;
        const char *osdKind = nullptr;
    } actions[] = {
        {"increase_brightness_dynamic_contrast", &BrightlessController::brightness, 52, 56, "brightness"},
        {"decrease_brightness_dynamic_contrast", &BrightlessController::brightness, 54, 50, "brightness"},
        {"increase_contrast", &BrightlessController::contrast, 52, 56},
        {"decrease_contrast", &BrightlessController::contrast, 54, 50},
        {"increase_volume", &BrightlessController::volume, 52, 56, "volume"},
        {"decrease_volume", &BrightlessController::volume, 54, 50, "volume"},
        {"change_input_device", &BrightlessController::input_source_code, 1, 15},
    };
    for (int i = 0; const auto &action : actions) {
        const auto id = QString::fromLatin1(action.id);
        const auto key = i == 0 ? binding : QStringLiteral("Ctrl+Alt+Shift+F%1").arg(12 + i);
        check(desktop.setShortcut(id, key), id + ": could not register shortcut");
        const auto post = [&](bool repeat) {
#ifdef Q_OS_WIN
            Q_UNUSED(repeat);
            return PostThreadMessageW(GetCurrentThreadId(), WM_HOTKEY, WPARAM(i + 1), 0) != FALSE;
#else
            return plasma.activate(bus, app.applicationName(), id, repeat);
#endif
        };
        osdEvents.clear();
        for (const bool held : {false, true}) {
            const auto context = id + (held ? " (hold): " : " (tap): ");
            check(post(held) && (!held || post(true)), context + "could not send activation");
            const int expected = held ? action.hold : action.tap;
            check(waitFor([&] { return (controller.*action.value)(0) == expected
                                   && (controller.*action.value)(1) == expected; }),
                  context + "incorrect value on one or both monitors");
            const int expectedOsds = action.osdKind ? (held ? 3 : 1) : 0;
            check(osdEvents.size() == expectedOsds, context + "incorrect number of OSD events");
            if (expectedOsds) {
                check(osdEvents.last() == qMakePair(QString::fromLatin1(action.osdKind), expected),
                      context + "incorrect OSD kind or value");
            }
        }
        ++i;
    }
#ifdef Q_OS_WIN
    constexpr int conflictId = 0x6ffd;
    check(RegisterHotKey(nullptr, conflictId, MOD_CONTROL | MOD_ALT | MOD_SHIFT, VK_F10),
          "could not reserve conflict-test shortcut");
    check(!desktop.setShortcut(first, QStringLiteral("Ctrl+Alt+Shift+F10")),
          "occupied Windows shortcut was accepted");
    UnregisterHotKey(nullptr, conflictId);
    check(settings.value(QStringLiteral("shortcuts/") + first).toString() == binding,
          "system conflict overwrote saved binding");
    auto *dispatcher = QAbstractEventDispatcher::instance();
    const auto eventType = QByteArrayLiteral("windows_generic_MSG");
    MSG message{};
    message.message = WM_HOTKEY;
    message.wParam = 1;
    qintptr result = 123;
    check(dispatcher->filterNativeEvent(eventType, &message, &result)
              && result == 0 && controller.brightness(0) == 52,
          "hotkey with a result pointer was not handled");
    check(dispatcher->filterNativeEvent(eventType, &message, nullptr)
              && controller.brightness(0) == 54,
          "hotkey with a null result pointer was not handled");
    for (const WPARAM id : {WPARAM(0), WPARAM(8)}) {
        message.wParam = id;
        result = 123;
        check(!dispatcher->filterNativeEvent(eventType, &message, &result) && result == 123,
              "unknown hotkey ID was consumed");
    }
    message.message = WM_NULL;
    message.wParam = 1;
    check(!dispatcher->filterNativeEvent(eventType, &message, &result)
              && result == 123 && controller.brightness(0) == 54,
          "unrelated message triggered a shortcut");

    check(desktop.setShortcut(first, QStringLiteral("Ctrl+Alt+Shift+F10")), "shortcut replacement failed");
    check(desktop.setShortcut(first, QString()), "shortcut removal failed");
    message.message = WM_HOTKEY;
    check(!dispatcher->filterNativeEvent(eventType, &message, nullptr), "removed hotkey remained active");
    check(desktop.setShortcut(first, binding), "shortcut reassignment failed");
#endif
    desktop.setShortcutsEnabled(false);
    check(!desktop.shortcutsEnabled(), "disable switch failed");
    check(desktop.shortcutActions().first().toMap().value(QStringLiteral("sequence")).toString() == binding,
          "disabling forgot the assignment");
#ifdef Q_OS_WIN
    check(!dispatcher->filterNativeEvent(eventType, &message, nullptr), "disabled hotkey remained active");
#endif
    desktop.setShortcutsEnabled(true);
    check(desktop.shortcutActions().first().toMap().value(QStringLiteral("sequence")).toString() == binding,
          "re-enabling forgot the assignment");
    desktop.setShortcutsEnabled(false);
    DesktopIntegration restored;
    restored.attach(&controller);
    check(!restored.shortcutsEnabled()
          && restored.shortcutActions().first().toMap().value(QStringLiteral("sequence")).toString() == binding,
          "restored integration did not retain the disabled assignment");
#ifndef Q_OS_WIN
    BrightlessController startupController;
    startupController.setHideTrayIcon(true);
    startupController.setPlasmaGlobalShortcuts(true);
    const auto component = app.applicationName();
    const auto name = component + '/' + first;
    const auto appKey = QStringLiteral("shortcuts/") + first;
    const auto otherBinding = QStringLiteral("Ctrl+Alt+Shift+F10");
    const auto reset = [&] {
        settings.remove(QStringLiteral("shortcuts"));
        plasma.shortcuts.clear();
        plasma.registrations.clear();
    };

    for (const auto &nativeBinding : {binding, otherBinding}) {
        reset();
        settings.setValue(appKey, binding);
        plasma.add(component, first, nativeBinding);
        DesktopIntegration startup;
        startup.attach(&startupController);
        check(settings.value(appKey).toString() == binding, "Plasma silently overwrote saved app settings");
        if (nativeBinding == binding) {
            check(startup.shortcutError().isEmpty(), "same-action Plasma binding reported as a conflict");
            check(plasma.registrations.count(name) == 1, "matching shortcut registered more than once at startup");
        } else {
            check(startup.shortcutError().contains(nativeBinding) && !plasma.registrations.contains(name),
                  "mismatched application and Plasma bindings were not reported and skipped");
            check(plasma.shortcuts.value(name).keys == QList<QKeySequence>{QKeySequence(nativeBinding)},
                  "startup silently overwrote the mismatched Plasma binding");
            plasma.failNextRegistration = true;
            check(!startup.setShortcut(first, binding)
                  && plasma.shortcuts.value(name).keys == QList<QKeySequence>{QKeySequence(nativeBinding)}
                  && settings.value(appKey).toString() == binding,
                  "failed mismatch resolution discarded the previous Plasma binding");
            check(startup.setShortcut(first, binding) && startup.shortcutError().isEmpty(),
                  "explicit shortcut assignment did not resolve the mismatch");
        }
        check(plasma.shortcuts.value(name).keys == QList<QKeySequence>{QKeySequence(binding)},
              "resolved binding does not match application settings");
    }

    for (const auto &conflictingComponent : {QStringLiteral("kwin"), component}) {
        reset();
        settings.setValue(appKey, binding);
        plasma.add(component, first, otherBinding);
        plasma.add(conflictingComponent, second, binding);
        if (conflictingComponent == component)
            settings.setValue(QStringLiteral("shortcuts/") + second, otherBinding);
        DesktopIntegration startup;
        startup.attach(&startupController);
        check(startup.shortcutError().contains(binding) && startup.shortcutError().contains(second),
              "startup did not report the conflicting Plasma key and action");
        check(!plasma.registrations.contains(name) && settings.value(appKey).toString() == binding,
              "startup activated or discarded a conflicted app shortcut");
        if (conflictingComponent != component)
            check(plasma.shortcuts.value(conflictingComponent + '/' + second).keys == QList<QKeySequence>{QKeySequence(binding)},
                  "startup changed another application's Plasma shortcut");
    }

    for (const bool removed : {false, true}) {
        reset();
        if (removed) settings.setValue(appKey, QString());
        plasma.add(component, first, binding);
        DesktopIntegration startup;
        startup.attach(&startupController);
        const auto expected = removed ? QString() : binding;
        check(startup.shortcutError().isEmpty() == !removed && settings.value(appKey).toString() == expected
              && startup.shortcutActions().first().toMap().value(QStringLiteral("sequence")).toString() == expected,
              "startup failed to import Plasma settings or resurrected a removed app binding");
        check(plasma.shortcuts.value(name).keys == QList<QKeySequence>{QKeySequence(binding)},
              "startup overwrote a Plasma binding while resolving an empty app setting");
    }

    reset();
    settings.setValue(appKey, binding);
    settings.setValue(QStringLiteral("shortcuts/") + second, binding);
    {
        DesktopIntegration startup;
        startup.attach(&startupController);
        check(startup.shortcutError().contains(binding) && !plasma.registrations.contains(name)
              && !plasma.registrations.contains(component + '/' + second),
              "duplicate app shortcuts were activated at startup");
    }

    reset();
    settings.setValue(appKey, binding + "; " + otherBinding);
    plasma.add(component, first, otherBinding + "; " + binding);
    {
        DesktopIntegration startup;
        startup.attach(&startupController);
        check(startup.shortcutError().isEmpty() && plasma.registrations.count(name) == 1,
              "same Plasma key set in a different order was rejected");
    }
#endif
    return 0;
}

#endif

#ifdef Q_OS_MACOS
int runMenuBarTest(int argc, char *argv[])
{
    QTemporaryDir config;
    if (!config.isValid()) return 1;
    qputenv("BRIGHTLESS_TEST_CONFIG", config.path().toUtf8());
    QApplication app(argc, argv);
    QPixmap icon(16, 16);
    icon.fill(Qt::black);
    app.setWindowIcon(QIcon(icon));
    BrightlessController controller;
    DesktopIntegration desktop;
    controller.setCloseToTray(true);
    desktop.attach(&controller);
    if (!desktop.trayAvailable() || app.quitOnLastWindowClosed() || desktop.shortcutsEnabled()
        || !desktop.shortcutActions().isEmpty() || desktop.setShortcut("volume", "Alt+V")) return 2;

    controller.setCloseToTray(false);
    if (!app.quitOnLastWindowClosed()) return 3;
    controller.setCloseToTray(true);
    controller.setHideTrayIcon(true);
    if (!app.quitOnLastWindowClosed()) return 4;
    controller.setHideTrayIcon(false);
    if (app.quitOnLastWindowClosed()) return 5;

    QMenu *menu = nullptr;
    for (auto *widget : app.topLevelWidgets()) {
        if (auto *candidate = qobject_cast<QMenu *>(widget)) menu = candidate;
    }
    if (!menu || menu->actions().size() != 3 || menu->actions().first()->text() != "Show Brightless"
        || menu->actions().last()->text() != "Quit") return 6;
    bool activated = false;
    QObject::connect(&desktop, &DesktopIntegration::activateRequested, &app, [&] { activated = true; });
    menu->actions().first()->trigger();
    if (!activated) return 7;

    QWindow window;
    window.show();
    app.processEvents();
    if (!window.close() || window.isVisible()) return 8;
    app.processEvents();
    brightless::macos::watchDockReopen(window, [&window] { window.show(); });
    if (!reopenFromDockForTest()) return 9;
    app.processEvents();
    if (!window.isVisible()) return 10;

    auto *quit = menu->actions().last();
    QTimer::singleShot(0, quit, &QAction::trigger);
    QTimer::singleShot(1000, &app, [&] { app.exit(11); });
    return app.exec();
}

int runDisplayWakeTest(int argc, char *argv[])
{
    QTemporaryDir config;
    if (!config.isValid()) return 1;
    qputenv("BRIGHTLESS_TEST_CONFIG", config.path().toUtf8());
    QApplication app(argc, argv);
    BrightlessController controller;
    osAvailableDevices = {QStringLiteral("monitor-0"), QStringLiteral("monitor-1")};
    initialize(controller);
    brightless::macos::watchDisplayWake(controller);
    const auto check = [](bool condition, const char *message) {
        if (!condition) qCritical().noquote() << "Display wake check failed:" << message;
        return condition;
    };
    const auto waitFor = [&](auto condition, int timeoutMs) {
        QElapsedTimer timer;
        timer.start();
        while (!condition() && timer.elapsed() < timeoutMs) {
            app.processEvents();
            QThread::msleep(1);
        }
        return condition();
    };
    int completedScans = 0;
    QObject::connect(&controller, &BrightlessController::loadingChanged, &app, [&] {
        if (controller.loading()) return;
        if (++completedScans == 1) failReads = false;
    });

    postMacWakeForTest(false);
    postMacDisplaySleepForTest();
    if (!check(!waitFor([&] { return completedScans != 0; }, 3500),
               "a new sleep did not cancel the pending wake scan")) return 1;

    failReads = true;
    responses[0][0x10] = {100, 72};
    postMacWakeForTest(false);
    if (!check(!controller.loading(), "the wake scan did not wait for displays to settle")) return 1;
    if (!check(waitFor([&] { return completedScans == 2; }, 7500) && controller.monitorCount() == 2
               && controller.brightness(0) == 72,
               "system wake with unchanged display IDs did not retry and read fresh hardware values")) return 1;

    responses[0][0x10] = {100, 81};
    postMacWakeForTest(true);
    postMacWakeForTest(true);
    if (!check(waitFor([&] { return completedScans == 3; }, 5500) && controller.brightness(0) == 81,
               "display-only wake did not rediscover the monitors")) return 1;
    if (!check(!waitFor([&] { return completedScans != 3; }, 2200),
               "duplicate wake notifications started redundant scans")) return 1;

    postMacWakeForTest(false);
    controller.setAutoDdcReconnect(false);
    return check(!waitFor([&] { return completedScans != 3; }, 3500),
                 "disabling automatic reconnect must prevent wake scans") ? 0 : 1;
}
#endif

int testMonitorDiscovery()
{
    const auto check = [](bool condition, const char *message) {
        if (!condition) qCritical().noquote() << "Monitor discovery check failed:" << message;
        return condition;
    };
    BrightlessController controller;
    initialize(controller);
    if (!check(controller.monitorCount() == 2, "expected two monitors before disconnect")) return 1;

    controller.set_ddc_delay(0);
    disconnectOnWrite = true;
    controller.set_brightness(0, 60);
    const bool started = writeStarted.tryAcquire(1, 5000);
    controller.set_brightness(0, 70);
    controller.set_brightness(1, 80);
    finishWrite.release();
    if (!check(started, "DDC write did not start")) return 1;
    QElapsedTimer timer;
    timer.start();
    while (controller.monitor_available(0) && timer.elapsed() < 5000) {
        QCoreApplication::processEvents();
        QThread::msleep(1);
    }
    if (!check(!controller.monitor_available(0) && controller.monitor_available(1)
               && controller.operationError().contains(QStringLiteral("Simulated disconnect")),
               "only the failed monitor should be marked unavailable")) return 1;
    controller.set_brightness(0, 90);
    if (!check(controller.brightness(0) == 70 && controller.adjustAllBrightness(1) == 82,
               "disconnected monitor still accepts adjustments")) return 1;
    initialize(controller);
    if (!check(writes[0].empty() && writes[1] == std::map<int, int>{{0x10, 82}},
               "queued writes were replayed on the disconnected monitor")) return 1;
    if (!check(controller.monitor_available(0) && controller.brightness(0) == 50
               && controller.operationError().isEmpty(),
               "manual refresh did not restore fresh values and clear the disconnect error")) return 1;
    writes = {};

    controller.set_ddc_delay(1500);
    controller.set_brightness(1, 73);
    controller.set_volume(1, 23);
    if (!check(writes[0].empty() && writes[1].empty(), "expected queued DDC writes")) return 1;
    connectedMonitors[0] = false;
    controller.initialize();
    if (!check(controller.loading() && controller.monitorCount() == 0
               && controller.adjustAllBrightness(1) == -1 && controller.adjustAllVolume(1) == -1,
               "old monitor indices must not accept adjustments during discovery")) return 1;
    controller.set_brightness(0, 99);
    waitForDiscovery(controller);
    if (!check(controller.monitorCount() == 1 && controller.ddcMonitors().size() == 1
               && controller.ddcMonitors().first().toMap().value("id").toString() == QStringLiteral("monitor-1"),
               "disconnected monitor remained listed")) return 1;
    if (!check(writes[0].empty() && writes[1] == std::map<int, int>{{0x10, 73}, {0x62, 23}},
               "pending writes were lost or applied to the wrong monitor")) return 1;

    writes = {};
    controller.set_brightness(0, 42);
    initialize(controller);
    if (!check(writes[0].empty() && writes[1] == std::map<int, int>{{0x10, 42}},
               "the surviving monitor did not take over index zero")) return 1;

    connectedMonitors[1] = false;
    initialize(controller);
    if (!check(controller.monitorCount() == 0 && controller.ddcMonitors().isEmpty()
               && !controller.startupError().isEmpty(), "empty discovery was not reported")) return 1;

    connectedMonitors[1] = true;
    responses[1][0x10] = {200, 130};
    osAvailableDevices = {QStringLiteral("monitor-1")};
    initialize(controller);
    if (!check(controller.monitorCount() == 1 && controller.startupError().isEmpty()
               && controller.brightness(0) == 65, "reconnecting did not restore hardware readback")) return 1;

    const auto waitFor = [](auto condition) {
        QElapsedTimer timeout;
        timeout.start();
        while (!condition() && timeout.elapsed() < 7000) {
            QCoreApplication::processEvents();
            QThread::msleep(1);
        }
        return condition();
    };
    const auto waitForAvailabilityCheck = [&] {
        const auto previous = availabilityChecks;
        return waitFor([&] { return availabilityChecks > previous; });
    };
    int completedScans = 0;
    QEventLoop reconnectLoop;
    QObject::connect(&controller, &BrightlessController::loadingChanged, &reconnectLoop, [&] {
        if (controller.loading()) return;
        ++completedScans;
        if (completedScans == 1) failReads = false;
    });

    osAvailableDevices.clear();
    if (!check(waitForAvailabilityCheck() && !controller.loading() && completedScans == 0,
               "an unavailable device must not start a DDC scan")) return 1;
    failReads = true;
    responses[1][0x10] = {200, 150};
    osAvailableDevices = {QStringLiteral("monitor-1")};
    if (!check(waitFor([&] { return completedScans == 2; })
               && controller.monitor_available(0) && controller.brightness(0) == 75,
                "automatic reconnect did not retry an incomplete scan and read fresh hardware values")) return 1;
    if (!check(waitForAvailabilityCheck() && !controller.loading() && completedScans == 2,
               "unchanged device state must not start another DDC scan")) return 1;

    failReads = true;
    osAvailableDevices.append(QStringLiteral("monitor-0"));
    if (!check(waitFor([&] { return completedScans == 3; }),
               "newly available device did not trigger a scan")) return 1;
    osAvailableDevices.clear();
    if (!check(waitForAvailabilityCheck() && !controller.loading() && completedScans == 3,
               "retry must not scan when devices are no longer available")) return 1;

    controller.setAutoDdcReconnect(false);
    osAvailableDevices = {QStringLiteral("monitor-1")};
    QTimer::singleShot(2200, &reconnectLoop, &QEventLoop::quit);
    reconnectLoop.exec();
    BrightlessController restored;
    if (!check(!controller.loading() && completedScans == 3 && !restored.autoDdcReconnect(),
               "disabling automatic reconnect must stop automatic scans and persist")) return 1;
    failReads = false;
    initialize(controller);
    return check(completedScans == 4 && controller.monitor_available(0),
                 "disabling automatic reconnect must preserve manual refresh") ? 0 : 1;
}

int runTests(int argc, char *argv[])
{
    QTemporaryDir config;
    if (!config.isValid()) {
        return 1;
    }
    qputenv("BRIGHTLESS_TEST_CONFIG", config.path().toUtf8());
    QCoreApplication app(argc, argv);
    if (app.arguments().contains(QStringLiteral("--monitor-discovery"))) return testMonitorDiscovery();

    BrightlessController controller;
    if (controller.ddc_delay() != 0) {
        return 2;
    }
    controller.set_ddc_delay(1600);
    if (controller.ddc_delay() != 1500) {
        return 3;
    }
    controller.set_ddc_delay(-1);
    if (controller.ddc_delay() != 0) {
        return 4;
    }
    controller.set_ddc_delay(750);
    controller.flushSettings();
    if (BrightlessController restored; restored.ddc_delay() != 750) {
        return 5;
    }

    for (const int defaultCode : {0x10, 0x12, 0x62, 0x60, 0xd6}) {
        if (controller.vcp_code(defaultCode) != defaultCode
            || !controller.set_vcp_code(defaultCode, 0xe0)
            || controller.vcp_code(defaultCode) != 0xe0) {
            return 19;
        }
        if (BrightlessController restored; restored.vcp_code(defaultCode) != 0xe0) {
            return 20;
        }
        if (controller.set_vcp_code(defaultCode, -1)
            || controller.set_vcp_code(defaultCode, 256)
            || controller.set_vcp_code(defaultCode, 0xe0)
            || controller.vcp_code(defaultCode) != 0xe0) {
            return 21;
        }
        if (!controller.set_vcp_code(defaultCode, 0)
            || !controller.set_vcp_code(defaultCode, 255)
            || !controller.set_vcp_code(defaultCode, defaultCode)) {
            return 22;
        }
        if (BrightlessController restored; restored.vcp_code(defaultCode) != defaultCode) {
            return 23;
        }
    }
    if (controller.set_vcp_code(0x99, 0xe0)) {
        return 24;
    }

    if (controller.hideBrightness() || controller.hideContrast() || controller.hideVolume()
        || controller.hideInput() || controller.hideTrayIcon()) {
        return 9;
    }
    controller.setHideBrightness(true);
    controller.setHideContrast(true);
    controller.setHideVolume(true);
    controller.setHideInput(true);
    controller.setHideTrayIcon(true);
    if (!controller.hideBrightness() || !controller.hideContrast() || !controller.hideVolume()
        || !controller.hideInput() || !controller.hideTrayIcon() || !controller.closeToTray()) {
        return 10;
    }
    controller.setCloseToTray(false);
    controller.setHideTrayIcon(false);
    if (controller.closeToTray() || controller.hideTrayIcon()) {
        return 11;
    }
    controller.setHideTrayIcon(true);
    if (BrightlessController restored;
        !restored.hideBrightness() || !restored.hideContrast() || !restored.hideVolume()
        || !restored.hideInput() || !restored.hideTrayIcon() || restored.closeToTray()) {
        return 12;
    }

    int trayClickChanges = 0;
    QObject::connect(&controller, &BrightlessController::hideOnTrayClickChanged,
                     &app, [&] { ++trayClickChanges; });
    if (!controller.hideOnTrayClick()) {
        std::cerr << "Hide on tray click should default to enabled\n";
        return 1;
    }
    controller.setHideOnTrayClick(true);
    controller.setHideOnTrayClick(false);
    controller.setHideOnTrayClick(false);
    if (BrightlessController restored; restored.hideOnTrayClick() || trayClickChanges != 1) {
        std::cerr << "Disabling hide on tray click was not saved or notified correctly\n";
        return 1;
    }
    controller.setHideOnTrayClick(true);
    if (BrightlessController restored; !restored.hideOnTrayClick() || trayClickChanges != 2) {
        std::cerr << "Hide on tray click was not saved or notified correctly\n";
        return 1;
    }

    if (controller.autostartAsTrayIcon()) {
        return 13;
    }
    if (controller.plasmaGlobalShortcuts()) {
        return 16;
    }
    controller.setPlasmaGlobalShortcuts(true);
    if (BrightlessController restored; !restored.plasmaGlobalShortcuts()) {
        return 17;
    }
    controller.setPlasmaGlobalShortcuts(false);
    if (BrightlessController restored; restored.plasmaGlobalShortcuts()) {
        return 18;
    }
    controller.setAutostartAsTrayIcon(true);
    if (BrightlessController restored; !restored.autostartAsTrayIcon()) {
        return 14;
    }

    const auto path = QDir(config.path()).filePath(QStringLiteral("autostart/brightless.desktop"));
    if (controller.autostart() || QFileInfo::exists(path)) {
        return 6;
    }

    controller.setAutostart(true);
#ifdef Q_OS_MACOS
    if (controller.autostart() || QFileInfo::exists(path) || controller.operationError().isEmpty()) {
        return 7;
    }
#else
    QFile file(path);
    if (!controller.autostart() || !file.open(QIODevice::ReadOnly)) {
        return 7;
    }
    const auto entry = file.readAll();
    if (!entry.startsWith("[Desktop Entry]\n")
        || !entry.contains(QCoreApplication::applicationFilePath().toUtf8())
        || !entry.contains(" --autostart\n")) {
        return 8;
    }

    controller.setAutostartAsTrayIcon(false);
    QFile updatedFile(path);
    if (!updatedFile.open(QIODevice::ReadOnly) || updatedFile.readAll() != entry) {
        return 15;
    }

    file.close();
    updatedFile.close(); // Windows cannot remove files while these readers are open.
    controller.setAutostart(false);
#endif

    if (controller.vcp_per_monitor()) {
        return 27;
    }
    initialize(controller);
    const auto displays = controller.ddcMonitors();
    const auto first = displays[0].toMap().value("id").toString();
    const auto second = displays[1].toMap().value("id").toString();
    if (first == second || controller.monitorCount() != 2) {
        return 28;
    }
    const std::array defaults{0x10, 0x12, 0x62, 0x60, 0xd6};
    for (int i = 0; i < 5; ++i) {
        controller.set_vcp_code(defaults[i], 0xa0 + i);
        controller.set_vcp_code(defaults[i], 0xb0 + i, first);
        controller.set_vcp_code(defaults[i], 0xc0 + i, second);
    }
    controller.set_vcp_per_monitor(true);
    {
        BrightlessController restored;
        if (!restored.vcp_per_monitor()) {
            return 29;
        }
        reverseMonitors = true;
        reads = {};
        initialize(restored);
        for (int i = 0; i < 5; ++i) {
            if (restored.vcp_code(defaults[i], first) != 0xb0 + i
                || restored.vcp_code(defaults[i], second) != 0xc0 + i
                || restored.vcp_code(defaults[i]) != 0xa0 + i
                || !reads[0].contains(0xb0 + i) || !reads[1].contains(0xc0 + i)) {
                return 30;
            }
        }
        restored.set_brightness(1, 40);
        restored.set_contrast(1, 30);
        restored.set_volume(1, 20);
        restored.set_input_source(1, 17);
        restored.set_power_mode(1, 1);
        restored.set_dynamic_contrast_brightness(0, 60);
        initialize(restored); // Flush and wait for the asynchronous writes.
        if (writes[0] != std::map<int, int>{{0xb0, 40}, {0xb1, 30}, {0xb2, 20}, {0xb3, 17}, {0xb4, 1}}
            || writes[1] != std::map<int, int>{{0xc0, 60}, {0xc1, 42}}) {
            return 31;
        }
        restored.set_vcp_per_monitor(false);
        reads = {};
        writes = {};
        initialize(restored);
        restored.adjustAllBrightness(1);
        initialize(restored);
        if (writes[0] != std::map<int, int>{{0xa0, 52}}
            || writes[1] != std::map<int, int>{{0xa0, 52}}) {
            return 32;
        }
        for (int i = 0; i < 5; ++i) {
            if (!reads[0].contains(0xa0 + i) || !reads[1].contains(0xa0 + i)) {
                return 33;
            }
        }
        restored.set_vcp_code(0x10, 0x10, first);
        if (restored.vcp_code(0x10, first) != 0x10 || restored.vcp_code(0x10, second) != 0xc0
            || restored.set_vcp_code(0x10, 256, second)) {
            return 34;
        }
        failReads = true;
        initialize(restored);
        if (restored.monitorCount() != 0 || restored.ddcMonitors().size() != 2) {
            return 35; // Failed VCP reads must not prevent fixing the monitor's codes.
        }
        failReads = false;
    }
    if (BrightlessController restored; restored.vcp_per_monitor()
        || restored.vcp_code(0x10, first) != 0x10 || restored.vcp_code(0x10, second) != 0xc0) {
        return 36;
    }

    QFile settings(QDir(config.path()).filePath(QStringLiteral("brightless/settings.json")));
    if (!settings.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        return 25;
    }
    settings.write(R"({"vcp_codes":{"10":-1,"12":256,"62":"e0","60":1.5,"d6":224,"99":225},)"
                   R"("vcp_per_monitor":"true","monitor_vcp_codes":{"test":{"10":-1,"12":256,"62":"e0","60":1.5,"d6":225,"99":226}}})");
    settings.close();
    BrightlessController restored;
    if (restored.vcp_code(0x10) != 0x10 || restored.vcp_code(0x12) != 0x12
        || restored.vcp_code(0x62) != 0x62 || restored.vcp_code(0x60) != 0x60
        || restored.vcp_code(0xd6) != 0xe0 || restored.vcp_code(0x99) != 0x99
        || restored.vcp_per_monitor() || restored.vcp_code(0x10, "test") != 0x10
        || restored.vcp_code(0x12, "test") != 0x12 || restored.vcp_code(0x62, "test") != 0x62
        || restored.vcp_code(0x60, "test") != 0x60 || restored.vcp_code(0xd6, "test") != 0xe1
        || restored.vcp_code(0x99, "test") != 0x99) {
        return 26;
    }
    reverseMonitors = false;
    restored.set_scroll_step(2);
    responses[0] = {{0x62, {100, 40}}, {0x60, {0, 27}}};
    responses[1] = {{0x62, {200, 120}}, {0x60, {0, 17}}};
    initialize(restored);
    writes = {};
    if (restored.adjustAllVolume(1) != 52 || restored.volume(0) != 42
        || restored.volume(1) != 62 || restored.adjustAllVolume(-1) != 50) {
        return 37;
    }
    restored.adjustAllContrast(1);
    restored.changeAllInputSources();
    initialize(restored);
    if (writes[0] != std::map<int, int>{{0x62, 40}, {0x12, 52}, {0x60, 1}}
        || writes[1] != std::map<int, int>{{0x62, 120}, {0x12, 52}, {0x60, 18}}) {
        return 38;
    }
    writes = {};
    restored.adjustAllContrast(-1);
    initialize(restored);
    if (writes[0] != std::map<int, int>{{0x12, 48}}
        || writes[1] != std::map<int, int>{{0x12, 48}}) {
        return 39;
    }

    // Only supported monitors contribute to the volume OSD; clamp at both ends.
    responses[0] = {{0x62, {100, 99}}};
    responses[1] = {{0x62, {0, -1}}, {0x12, {0, -1}}, {0x60, {0, -1}}};
    initialize(restored);
    writes = {};
    if (restored.adjustAllVolume(1) != 100 || restored.adjustAllVolume(1) != 100
        || restored.adjustAllVolume(0) != 100) {
        return 40;
    }
    restored.adjustAllContrast(1);
    restored.changeAllInputSources();
    initialize(restored);
    if (writes[0] != std::map<int, int>{{0x62, 100}, {0x12, 52}} || !writes[1].empty()) {
        return 41;
    }
    responses[0][0x62] = {100, 1};
    initialize(restored);
    if (restored.adjustAllVolume(-1) != 0 || restored.adjustAllVolume(-1) != 0) {
        return 42;
    }
    initialize(restored);
    responses[0][0x62] = {0, -1};
    initialize(restored);
    writes = {};
    if (restored.adjustAllVolume(1) != -1) {
        return 43;
    }
    initialize(restored);
    if (!writes[0].empty() || !writes[1].empty()) {
        return 44;
    }
    failReads = true;
    initialize(restored);
    if (restored.adjustAllVolume(1) != -1 || restored.adjustAllBrightness(1) != -1) {
        return 45;
    }
    failReads = false;
    responses = {};
    scanDelay = 30;
    bool responsive = false;
    QTimer::singleShot(0, &app, [&] { responsive = restored.loading(); });
    initialize(restored);
    scanDelay = 0;
    if (!responsive) return 46; // Discovery must leave the GUI event loop responsive.

    restored.set_dynamic_contrast_enabled(true);
    responses[1][0x12] = {0, -1};
    initialize(restored);
    if (!restored.monitor_dynamic_contrast_enabled(0) || restored.monitor_dynamic_contrast_enabled(1)) return 47;
    writes = {};
    restored.adjustAllBrightness(1);
    initialize(restored);
    if (writes[0] != std::map<int, int>{{0x10, 52}, {0x12, 36}}
        || writes[1] != std::map<int, int>{{0x10, 52}}) return 48;

    failWrites = true;
    restored.adjustAllVolume(1);
    initialize(restored);
    if (!restored.operationError().contains(QStringLiteral("Simulated write failure"))) return 49;
    failWrites = false;

    restored.set_dynamic_contrast_global(false);
    restored.set_dynamic_contrast_per_monitor_ratio(true);
    restored.set_monitor_ratio(0, 0.5F);
    restored.set_monitor_ratio(1, 1.5F);
    restored.set_monitor_dynamic_contrast_enabled(0, false);
    restored.set_monitor_dynamic_contrast_enabled(1, true);
    responses = {};
    reverseMonitors = true;
    initialize(restored);
    if (restored.monitor_ratio(0) != 1.5F || restored.monitor_ratio(1) != 0.5F
        || !restored.monitor_dynamic_contrast_enabled(0) || restored.monitor_dynamic_contrast_enabled(1)) return 50;

    restored.set_scroll_step(7);
    if (BrightlessController before; before.scroll_step() != 2) return 51;
    restored.flushSettings();
    if (BrightlessController after; after.scroll_step() != 7) return 52;
    {
        BrightlessController deferred;
        deferred.set_scroll_step(9);
    }
    if (BrightlessController after; after.scroll_step() != 9) return 53;

    if (!settings.open(QIODevice::WriteOnly | QIODevice::Truncate)) return 54;
    settings.write(R"({"dynamic_contrast_enabled":true,"dynamic_contrast_global":false,)"
                   R"("dynamic_contrast_per_monitor_ratio":true,"monitor_ratios":{"Same model":1.2},)"
                   R"("monitor_dynamic_contrast":{"Same model":false}})");
    settings.close();
    {
        BrightlessController legacy;
        initialize(legacy);
        if (!qFuzzyCompare(legacy.monitor_ratio(0), 1.2F) || legacy.monitor_dynamic_contrast_enabled(0)) return 55;
        legacy.set_monitor_ratio(0, 0.8F);
        legacy.set_monitor_dynamic_contrast_enabled(0, true);
        legacy.flushSettings();
    }
    reverseMonitors = false;
    {
        BrightlessController migrated;
        initialize(migrated);
        if (!qFuzzyCompare(migrated.monitor_ratio(0), 1.2F) || migrated.monitor_dynamic_contrast_enabled(0)
            || !qFuzzyCompare(migrated.monitor_ratio(1), 0.8F) || !migrated.monitor_dynamic_contrast_enabled(1)) return 56;
    }
    testTimings(settings.fileName());
    testThemeMode(settings.fileName());
    testBatteryTimings();
    return controller.autostart() || QFileInfo::exists(path) ? 57 : 0;
}

int main(int argc, char *argv[])
{
#ifdef Q_OS_MACOS
    if (argc == 2 && std::strcmp(argv[1], "--menu-bar") == 0) {
        const auto result = runMenuBarTest(argc, argv);
        if (result) std::cerr << "Menu bar check failed: " << result << '\n';
        return result;
    }
    if (argc == 2 && std::strcmp(argv[1], "--display-wake") == 0)
        return runDisplayWakeTest(argc, argv);
#else
    if (argc == 2 && std::strcmp(argv[1], "--shortcuts") == 0)
        return runShortcutTests(argc, argv);
#endif
    const auto result = runTests(argc, argv);
    if (result) std::cerr << "Controller check failed: " << result << '\n';
    return result;
}
