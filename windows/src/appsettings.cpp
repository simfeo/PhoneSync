#include "appsettings.h"

#include <QDir>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QUuid>

#include <algorithm>

AppSettings::AppSettings()
    : m_settings(QSettings::IniFormat, QSettings::UserScope, QStringLiteral("simfeo"), QStringLiteral("PhoneSync"))
{
}

QString AppSettings::archiveRoot() const
{
    const QString fallback = QStandardPaths::writableLocation(QStandardPaths::PicturesLocation);
    return QDir::toNativeSeparators(m_settings.value(QStringLiteral("archiveRoot"), fallback).toString());
}

void AppSettings::setArchiveRoot(const QString& path)
{
    m_settings.setValue(QStringLiteral("archiveRoot"), QDir::fromNativeSeparators(path));
}

QStringList AppSettings::sources() const
{
    return m_settings.value(QStringLiteral("sources"), QStringList{ QStringLiteral("DCIM/Camera") }).toStringList();
}

void AppSettings::setSources(const QStringList& sources)
{
    m_settings.setValue(QStringLiteral("sources"), sources);
}

QString AppSettings::language() const
{
    return m_settings.value(QStringLiteral("language")).toString();
}

void AppSettings::setLanguage(const QString& code)
{
    if (code.isEmpty())
        m_settings.remove(QStringLiteral("language"));
    else
        m_settings.setValue(QStringLiteral("language"), code);
}

QString AppSettings::folderForDevice(const DeviceInfo& device) const
{
    if (!device.serial.isEmpty())
    {
        const QString bySerial = m_settings.value(serialKey(device.serial)).toString();
        if (!bySerial.isEmpty())
            return bySerial;
    }
    const QString byName = m_settings.value(nameKey(device.name)).toString();
    if (!byName.isEmpty())
    {
        // Entry written before serials were used: move it over on first sight.
        if (!device.serial.isEmpty())
        {
            m_settings.setValue(serialKey(device.serial), byName);
            m_settings.remove(nameKey(device.name));
        }
        return byName;
    }
    return suggestFolder(device.name);
}

void AppSettings::setFolderForDevice(const DeviceInfo& device, const QString& folder)
{
    m_settings.setValue(device.serial.isEmpty() ? nameKey(device.name) : serialKey(device.serial), folder);
}

namespace
{
    QString phoneKey(const QString& group, const QString& phoneId)
    {
        static const QRegularExpression nonAlnum(QStringLiteral("[^A-Za-z0-9]"));
        return group + QLatin1Char('/') + QString(phoneId).remove(nonAlnum);
    }
}

QVector<AppSettings::PairedPhone> AppSettings::pairedPhones() const
{
    m_settings.beginGroup(QStringLiteral("phones"));
    const QStringList ids = m_settings.childKeys();
    m_settings.endGroup();

    QVector<PairedPhone> out;
    for (const QString& id : ids)
    {
        PairedPhone phone;
        phone.id = id;
        phone.name = m_settings.value(phoneKey(QStringLiteral("phoneNames"), id), id).toString();
        phone.connected = phoneConnected(id);
        phone.lastSync = m_settings.value(phoneKey(QStringLiteral("phoneLastSync"), id)).toDateTime();
        out << phone;
    }
    std::sort(out.begin(), out.end(), [](const PairedPhone& a, const PairedPhone& b) { return a.name < b.name; });
    return out;
}

QString AppSettings::phoneToken(const QString& phoneId) const
{
    return m_settings.value(phoneKey(QStringLiteral("phones"), phoneId)).toString();
}

void AppSettings::setPhoneToken(const QString& phoneId, const QString& token)
{
    if (token.isEmpty())
        m_settings.remove(phoneKey(QStringLiteral("phones"), phoneId));
    else
        m_settings.setValue(phoneKey(QStringLiteral("phones"), phoneId), token);
}

void AppSettings::setPhoneName(const QString& phoneId, const QString& name)
{
    m_settings.setValue(phoneKey(QStringLiteral("phoneNames"), phoneId), name);
}

bool AppSettings::phoneConnected(const QString& phoneId) const
{
    return m_settings.value(phoneKey(QStringLiteral("phoneConnected"), phoneId), true).toBool();
}

void AppSettings::setPhoneConnected(const QString& phoneId, bool connected)
{
    m_settings.setValue(phoneKey(QStringLiteral("phoneConnected"), phoneId), connected);
}

void AppSettings::setPhoneLastSync(const QString& phoneId, const QDateTime& when)
{
    m_settings.setValue(phoneKey(QStringLiteral("phoneLastSync"), phoneId), when);
}

void AppSettings::removePhone(const QString& phoneId)
{
    for (const char* group : { "phones", "phoneNames", "phoneConnected", "phoneLastSync" })
        m_settings.remove(phoneKey(QLatin1String(group), phoneId));
}

DeviceInfo AppSettings::wifiDevice(const QString& phoneId, const QString& name)
{
    DeviceInfo device;
    device.wifi = true;
    device.id = QStringLiteral("wifi:") + phoneId;
    device.serial = QStringLiteral("wifi-") + phoneId;
    device.name = name;
    return device;
}

QString AppSettings::pcId()
{
    QString id = m_settings.value(QStringLiteral("pcId")).toString();
    if (id.isEmpty())
    {
        id = QUuid::createUuid().toString(QUuid::WithoutBraces);
        m_settings.setValue(QStringLiteral("pcId"), id);
    }
    return id;
}

QString AppSettings::suggestFolder(const QString& deviceName)
{
    // Archive folders predate this tool and follow "DCIM<model>", e.g. DCIMS10, DCIMS22.
    static const QRegularExpression galaxy(QStringLiteral("\\b(S\\d{1,2})\\b"), QRegularExpression::CaseInsensitiveOption);
    const auto match = galaxy.match(deviceName);
    if (match.hasMatch())
        return QStringLiteral("DCIM") + match.captured(1).toUpper();

    static const QRegularExpression owner(QStringLiteral("^\\S+'s\\s+"));
    static const QRegularExpression nonAlnum(QStringLiteral("[^A-Za-z0-9]"));
    QString model = deviceName;
    model.remove(owner).remove(nonAlnum);
    return QStringLiteral("DCIM") + model;
}

QString AppSettings::nameKey(const QString& deviceName)
{
    static const QRegularExpression nonAlnum(QStringLiteral("[^A-Za-z0-9]"));
    return QStringLiteral("devices/") + QString(deviceName).remove(nonAlnum);
}

QString AppSettings::serialKey(const QString& serial)
{
    static const QRegularExpression nonAlnum(QStringLiteral("[^A-Za-z0-9]"));
    return QStringLiteral("devicesBySerial/") + QString(serial).remove(nonAlnum);
}
