#pragma once

#include "wpd.h"

#include <QDateTime>
#include <QSettings>
#include <QStringList>

// Persistent preferences in %APPDATA%\simfeo\PhoneSync.ini, shared by GUI and CLI.
class AppSettings
{
public:
    AppSettings();

    QString archiveRoot() const;
    void setArchiveRoot(const QString& path);

    QStringList sources() const;
    void setSources(const QStringList& sources);

    // Name of the per-device folder under the archive root, e.g. "DCIMS22".
    // Keyed by serial number so renaming the phone keeps its folder; falls back to the name
    // when the driver reports no serial.
    QString folderForDevice(const DeviceInfo& device) const;
    void setFolderForDevice(const DeviceInfo& device, const QString& folder);

    // Wi-Fi phones paired with this PC, keyed by their Android ID.
    struct PairedPhone
    {
        QString id;
        QString name;
        bool connected = true;
        QDateTime lastSync;
    };
    QVector<PairedPhone> pairedPhones() const;
    QString phoneToken(const QString& phoneId) const;
    void setPhoneToken(const QString& phoneId, const QString& token);
    void setPhoneName(const QString& phoneId, const QString& name);
    // A disconnected phone stays paired but its syncs are turned away until reconnected.
    bool phoneConnected(const QString& phoneId) const;
    void setPhoneConnected(const QString& phoneId, bool connected);
    void setPhoneLastSync(const QString& phoneId, const QDateTime& when);
    void removePhone(const QString& phoneId);
    static DeviceInfo wifiDevice(const QString& phoneId, const QString& name);
    // Stable identity of this PC, told to phones so they recognise it after an IP change.
    QString pcId();

    // UI language code such as "de" or "zh_CN"; empty follows Windows.
    QString language() const;
    void setLanguage(const QString& code);

    static QString suggestFolder(const QString& deviceName);
    QString fileName() const { return m_settings.fileName(); }

private:
    static QString nameKey(const QString& deviceName);
    static QString serialKey(const QString& serial);
    mutable QSettings m_settings;
};
