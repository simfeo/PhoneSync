#pragma once

#include "appsettings.h"
#include "syncengine.h"
#include "wpd.h"

#include <QMainWindow>

class PhoneGlyph;
class QCheckBox;
class QComboBox;
class QDateEdit;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QProgressBar;
class QPushButton;
class QThread;
class QTimer;
class StatusPill;
class SyncOrb;

class MainWindow : public QMainWindow
{
    Q_OBJECT
public:
    explicit MainWindow(QWidget* parent = nullptr);
    ~MainWindow() override;

    void bringToFront();

protected:
    void closeEvent(QCloseEvent* event) override;
    void showEvent(QShowEvent* event) override;

private:
    enum class State { NoDevice, Scanning, Ready, UpToDate, Syncing, WifiWaiting, WifiReceiving, Done, Error };

    QWidget* buildDeviceCard();
    QWidget* buildCenter();
    QWidget* buildSettingsCard();
    QWidget* buildFooter();

    void refreshDevices();
    void onDeviceChanged();
    void onSettingsEdited();
    void scheduleScan();
    void startJob(bool dryRun);
    void onJobFinished(const SyncReport& report, bool dryRun);
    void setState(State state, const QString& headline = {}, const QString& detail = {});
    void updateLastSync();
    void updatePill();
    void log(const QString& text);
    SyncOptions currentOptions(bool dryRun) const;
    DeviceInfo currentDevice() const;

    AppSettings m_settings;
    QVector<DeviceInfo> m_devices;
    State m_state = State::NoDevice;
    bool m_loading = false;

    StatusPill* m_pill = nullptr;
    PhoneGlyph* m_phone = nullptr;
    QComboBox* m_deviceCombo = nullptr;
    QLabel* m_deviceHint = nullptr;
    QLabel* m_lastSync = nullptr;
    QLabel* m_lastSyncFiles = nullptr;

    SyncOrb* m_orb = nullptr;
    QLabel* m_headline = nullptr;
    QLabel* m_detail = nullptr;
    QPushButton* m_syncButton = nullptr;
    QPushButton* m_rescanButton = nullptr;

    QLineEdit* m_root = nullptr;
    QLineEdit* m_folder = nullptr;
    QDateEdit* m_date = nullptr;
    QLineEdit* m_sources = nullptr;
    QCheckBox* m_includeOlder = nullptr;
    QLabel* m_destPreview = nullptr;

    QProgressBar* m_progress = nullptr;
    QLabel* m_progressLabel = nullptr;
    QPlainTextEdit* m_log = nullptr;

    QTimer* m_poll = nullptr;
    QTimer* m_scanDebounce = nullptr;
    QThread* m_thread = nullptr;
    SyncEngine* m_engine = nullptr;
    bool m_pendingScan = false;
    bool m_firstRefresh = true;
    bool m_autoDate = true;
    QPushButton* m_autoChip = nullptr;
    class WifiServer* m_wifi = nullptr;
    class QSystemTrayIcon* m_tray = nullptr;
    bool m_quitting = false;
    void setupWifi();
    void setupTray();
    void showPairingDialog();
    void showPhonesDialog();
    void showAboutDialog();
    void quitApp();
    void setDateManually(const QDate& date);
    void setAutoDate(bool automatic);
};
