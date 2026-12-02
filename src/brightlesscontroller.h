#pragma once

#include <QDateTime>
#include <QHash>
#include <QObject>
#include <QSize>
#include <QStringList>
#include <QTimer>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

#include <cstdint>
#include <initializer_list>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

class QJsonObject;

class BrightlessController : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QString startup_error READ startupError NOTIFY startupErrorChanged)
    Q_PROPERTY(QString operation_error READ operationError NOTIFY operationErrorChanged)
    Q_PROPERTY(bool loading READ loading NOTIFY loadingChanged)
    Q_PROPERTY(QStringList monitor_names READ monitorNames NOTIFY monitorNamesChanged)
    Q_PROPERTY(QVariantList ddc_monitors READ ddcMonitors NOTIFY monitorNamesChanged)
    Q_PROPERTY(int monitor_count READ monitorCount NOTIFY monitorCountChanged)
    Q_PROPERTY(int revision READ revision NOTIFY revisionChanged)
    Q_PROPERTY(QVariantList timings READ timings NOTIFY timingsChanged)
    Q_PROPERTY(int battery_percent READ batteryPercent NOTIFY batteryPercentChanged)
    Q_PROPERTY(bool use_12_hour_time READ use12HourTime WRITE setUse12HourTime NOTIFY timeFormatChanged)
    Q_PROPERTY(bool close_to_tray READ closeToTray WRITE setCloseToTray NOTIFY closeToTrayChanged)
    Q_PROPERTY(bool auto_ddc_reconnect READ autoDdcReconnect WRITE setAutoDdcReconnect NOTIFY autoDdcReconnectChanged)
    Q_PROPERTY(bool hide_on_tray_click READ hideOnTrayClick WRITE setHideOnTrayClick NOTIFY hideOnTrayClickChanged)
    Q_PROPERTY(bool autostart READ autostart WRITE setAutostart NOTIFY autostartChanged)
    Q_PROPERTY(bool autostart_as_tray_icon READ autostartAsTrayIcon WRITE setAutostartAsTrayIcon NOTIFY autostartAsTrayIconChanged)
    Q_PROPERTY(bool plasma_global_shortcuts READ plasmaGlobalShortcuts WRITE setPlasmaGlobalShortcuts NOTIFY plasmaGlobalShortcutsChanged)
    Q_PROPERTY(QString theme_mode READ themeMode WRITE setThemeMode NOTIFY themeModeChanged)
    Q_PROPERTY(bool hide_brightness READ hideBrightness WRITE setHideBrightness NOTIFY visibilitySettingsChanged)
    Q_PROPERTY(bool hide_contrast READ hideContrast WRITE setHideContrast NOTIFY visibilitySettingsChanged)
    Q_PROPERTY(bool hide_volume READ hideVolume WRITE setHideVolume NOTIFY visibilitySettingsChanged)
    Q_PROPERTY(bool hide_input READ hideInput WRITE setHideInput NOTIFY visibilitySettingsChanged)
    Q_PROPERTY(bool hide_tray_icon READ hideTrayIcon WRITE setHideTrayIcon NOTIFY visibilitySettingsChanged)

public:
    explicit BrightlessController(QObject *parent = nullptr);
    ~BrightlessController() override;

    QString startupError() const;
    QString operationError() const { return operationError_; }
    bool loading() const { return loading_; }
    void setOperationError(const QString &error, const QString &disconnectedMonitorId = {});
    void flushSettings();
    QStringList monitorNames() const;
    QVariantList ddcMonitors() const;
    int monitorCount() const;
    int revision() const;
    bool closeToTray() const;
    void setCloseToTray(bool value);
    bool autoDdcReconnect() const { return autoDdcReconnect_; }
    void setAutoDdcReconnect(bool enabled);
    bool hideOnTrayClick() const;
    void setHideOnTrayClick(bool value);
    bool autostart() const;
    void setAutostart(bool value);
    bool autostartAsTrayIcon() const;
    void setAutostartAsTrayIcon(bool value);
    bool plasmaGlobalShortcuts() const;
    void setPlasmaGlobalShortcuts(bool value);
    QString themeMode() const { return themeMode_; }
    void setThemeMode(const QString &mode);
    bool hideBrightness() const;
    void setHideBrightness(bool value);
    bool hideContrast() const;
    void setHideContrast(bool value);
    bool hideVolume() const;
    void setHideVolume(bool value);
    bool hideInput() const;
    void setHideInput(bool value);
    bool hideTrayIcon() const;
    void setHideTrayIcon(bool value);
    QSize savedWindowSize() const;
    void saveWindowSize(const QSize &size);
    int adjustAllBrightness(int direction);
    void adjustAllContrast(int direction);
    int adjustAllVolume(int direction);
    void changeAllInputSources();
    bool use12HourTime() const { return use12HourTime_; }
    void setUse12HourTime(bool value);
    QVariantList timings() const;
    void runTimings(const QDateTime &now);
    int batteryPercent() const { return batteryPercent_; }
    void runBatteryTimings(std::optional<int> percentage);
    Q_INVOKABLE void add_timing();
    Q_INVOKABLE bool update_timing(int index, const QVariantMap &entry);
    Q_INVOKABLE void remove_timing(int index);

    Q_INVOKABLE void initialize();
    void refreshAfterDisplayWake();
    Q_INVOKABLE bool monitor_available(int index) const;
    Q_INVOKABLE int brightness(int index) const;
    Q_INVOKABLE void set_brightness(int index, int value);
    Q_INVOKABLE int contrast(int index) const;
    Q_INVOKABLE void set_contrast(int index, int value);
    Q_INVOKABLE int volume(int index) const;
    Q_INVOKABLE void set_volume(int index, int value);
    Q_INVOKABLE int input_source_code(int index) const;
    Q_INVOKABLE void set_input_source(int index, int code);
    Q_INVOKABLE int power_mode_code(int index) const;
    Q_INVOKABLE void set_power_mode(int index, int code);
    Q_INVOKABLE bool supports_contrast(int index) const;
    Q_INVOKABLE bool supports_volume(int index) const;
    Q_INVOKABLE bool supports_input_source(int index) const;
    Q_INVOKABLE bool supports_power_mode(int index) const;

    Q_INVOKABLE int scroll_step() const;
    Q_INVOKABLE void set_scroll_step(int value);
    Q_INVOKABLE bool vcp_per_monitor() const;
    Q_INVOKABLE void set_vcp_per_monitor(bool value);
    Q_INVOKABLE int vcp_code(int defaultCode, const QString &monitorId = {}) const;
    Q_INVOKABLE bool set_vcp_code(int defaultCode, int code, const QString &monitorId = {});
    Q_INVOKABLE int ddc_delay() const;
    Q_INVOKABLE void set_ddc_delay(int value);
    Q_INVOKABLE bool dynamic_contrast_enabled() const;
    Q_INVOKABLE void set_dynamic_contrast_enabled(bool value);
    Q_INVOKABLE bool dynamic_contrast_global() const;
    Q_INVOKABLE void set_dynamic_contrast_global(bool value);
    Q_INVOKABLE float dynamic_contrast_ratio() const;
    Q_INVOKABLE void set_dynamic_contrast_ratio(float value);
    Q_INVOKABLE bool dynamic_contrast_per_monitor_ratio() const;
    Q_INVOKABLE void set_dynamic_contrast_per_monitor_ratio(bool value);
    Q_INVOKABLE bool monitor_dynamic_contrast_enabled(int index) const;
    Q_INVOKABLE void set_monitor_dynamic_contrast_enabled(int index, bool value);
    Q_INVOKABLE float monitor_ratio(int index) const;
    Q_INVOKABLE void set_monitor_ratio(int index, float value);
    Q_INVOKABLE void set_dynamic_contrast_brightness(int index, int value);

signals:
    void startupErrorChanged();
    void operationErrorChanged();
    void loadingChanged();
    void monitorNamesChanged();
    void monitorCountChanged();
    void revisionChanged();
    void timingsChanged();
    void batteryPercentChanged();
    void timeFormatChanged();
    void closeToTrayChanged();
    void autoDdcReconnectChanged();
    void hideOnTrayClickChanged();
    void autostartChanged();
    void autostartAsTrayIconChanged();
    void plasmaGlobalShortcutsChanged();
    void visibilitySettingsChanged();
    void themeModeChanged();

private:
    struct Monitor;
    struct DdcWorker;
    struct Timing {
        QString time;
        QString monitorId;
        int control = 0x10;
        int value = 50;
        bool enabled = false;
        QDate lastRun;
        QString trigger = QStringLiteral("time");
        int batteryPercent = 20;
        QString batteryCondition = QStringLiteral("below");
        bool batteryMatched = false;
    };
    static std::optional<Timing> parseTiming(const QJsonObject &entry);
    void applyTiming(const Timing &timing);
    void refreshBattery();

    Monitor *monitorAt(int index);
    const Monitor *monitorAt(int index) const;
    void setVisibilitySetting(bool &setting, bool value);
    void bumpRevision();
    void refreshDynamicContrastState();
    void sendVcp(Monitor &monitor,
                 std::initializer_list<std::pair<std::uint8_t, std::uint16_t>> writes);
    void flushDdcWrites();
    void checkDdcAvailability();
    void scanMonitors(bool retryIfIncomplete);
    void loadSettings();
    void saveSettings();

    QString startupError_;
    QString operationError_;
    QString disconnectedMonitorId_;
    bool loading_ = false;
    bool rescanRequested_ = false;
    QStringList availableDdcDevices_;
    bool displayWakePending_ = false;
    bool retryDdcReconnect_ = false;
    QTimer reconnectTimer_;
    QTimer settingsTimer_;
    QTimer timingTimer_;
    QTimer batteryTimer_;
    int batteryPercent_ = -1;
    bool batteryReadPending_ = false;
    std::vector<Timing> timings_;
    bool use12HourTime_ = false;
    std::vector<std::unique_ptr<Monitor>> monitors_;
    QVariantList ddcMonitors_;
    int revision_ = 0;
    QTimer ddcTimer_;
    std::unique_ptr<DdcWorker> ddcWorker_;

    int scrollStep_ = 2;
    int ddcDelay_ = 0;
    QHash<int, int> vcpCodes_;
    bool vcpPerMonitor_ = false;
    QHash<QString, QHash<int, int>> monitorVcpCodes_;
    bool closeToTray_ = true;
    bool autoDdcReconnect_ = true;
    bool hideOnTrayClick_ = true;
    bool autostartAsTrayIcon_ = false;
    bool plasmaGlobalShortcuts_ = false;
    QString themeMode_ = QStringLiteral("auto");
    bool hideBrightness_ = false;
    bool hideContrast_ = false;
    bool hideVolume_ = false;
    bool hideInput_ = false;
    bool hideTrayIcon_ = false;
    QSize savedWindowSize_;
    bool dynamicContrastEnabled_ = false;
    bool dynamicContrastGlobal_ = true;
    double dynamicContrastRatio_ = 0.7;
    bool dynamicContrastPerMonitorRatio_ = false;
    QHash<QString, bool> monitorDynamicContrast_;
    QHash<QString, double> monitorRatios_;
};
