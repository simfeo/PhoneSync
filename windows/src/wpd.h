#pragma once

#include <QDateTime>
#include <QString>
#include <QVector>

#include <functional>
#include <memory>

struct DeviceInfo
{
    QString id;
    QString name;
    QString serial; // filled on demand by wpd::readSerial; "wifi-<android id>" for Wi-Fi phones
    bool wifi = false;
};

struct RemoteFile
{
    QString objectId;
    QString name;
    quint64 size = 0;
    QDateTime modified;
};

// Initializes COM for the current thread for as long as the object lives.
class ComScope
{
public:
    explicit ComScope(bool apartmentThreaded = false);
    ~ComScope();
    ComScope(const ComScope&) = delete;
    ComScope& operator=(const ComScope&) = delete;

private:
    bool m_owns = false;
};

namespace wpd
{
    QVector<DeviceInfo> listDevices();

    // Opens the device, so call it once per connection rather than on every poll.
    QString readSerial(const QString& deviceId);
}

// Read-only view of an MTP device (phone) through Windows Portable Devices.
class MtpDevice
{
public:
    MtpDevice();
    ~MtpDevice();

    bool open(const QString& deviceId, QString* error);
    QString serialNumber();

    // Resolves a path such as "DCIM/Camera" inside every storage of the device.
    QVector<QString> findFolders(const QString& path);

    QVector<RemoteFile> listFilesRecursive(const QString& folderId, const std::function<bool()>& cancelled);

    // onChunk receives the byte count of each chunk; returning false aborts the transfer.
    bool download(const RemoteFile& file, const QString& destPath,
                  const std::function<bool(quint64)>& onChunk, QString* error);

private:
    struct Impl;
    std::unique_ptr<Impl> d;
};
