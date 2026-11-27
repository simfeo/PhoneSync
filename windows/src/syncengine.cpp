#include "syncengine.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QSet>

#include <algorithm>

QString SyncEngine::deviceDir(const SyncOptions& options)
{
    return QDir(options.archiveRoot).filePath(options.deviceFolder);
}

LastSync SyncEngine::lastSync(const QString& deviceDir)
{
    LastSync result;
    const QDir dir(deviceDir);
    for (const QString& name : dir.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name | QDir::Reversed))
    {
        const QDate date = QDate::fromString(name, Qt::ISODate);
        if (date.isValid())
        {
            result.date = date;
            result.files = QDir(dir.filePath(name)).entryList(QDir::Files).size();
            break;
        }
    }
    return result;
}

bool SyncEngine::isVideo(const QString& name)
{
    static const QSet<QString> videoExt{ QStringLiteral("mp4"), QStringLiteral("mov"), QStringLiteral("3gp"),
                                         QStringLiteral("mkv"), QStringLiteral("webm"), QStringLiteral("avi") };
    return videoExt.contains(QFileInfo(name).suffix().toLower());
}

QString SyncEngine::formatBytes(quint64 bytes)
{
    if (bytes >= 1024ull * 1024 * 1024)
        return QStringLiteral("%1 GB").arg(bytes / (1024.0 * 1024 * 1024), 0, 'f', 2);
    if (bytes >= 1024ull * 1024)
        return QStringLiteral("%1 MB").arg(bytes / (1024.0 * 1024), 0, 'f', 1);
    return QStringLiteral("%1 KB").arg((bytes + 1023) / 1024);
}

SyncPlan SyncEngine::plan(const SyncOptions& options, const QVector<RemoteFile>& phoneFiles)
{
    SyncPlan result;
    const QString archiveDir = deviceDir(options);

    // "New" means not present anywhere in the device archive. Matching is by file name:
    // phone cameras name files by capture timestamp, so a name identifies a shot.
    QSet<QString> archived;
    QDateTime newestArchived;
    for (QDirIterator it(archiveDir, QDir::Files, QDirIterator::Subdirectories); it.hasNext();)
    {
        it.next();
        const QFileInfo info = it.fileInfo();
        if (info.suffix().compare(QStringLiteral("part"), Qt::CaseInsensitive) == 0)
            continue;
        archived.insert(info.fileName().toLower());
        if (!newestArchived.isValid() || info.lastModified() > newestArchived)
            newestArchived = info.lastModified();
    }

    // Without a cutoff, photos deliberately deleted from the archive would come back on every sync.
    // A day of slack covers clock skew and partial earlier syncs; the name check prevents duplicates.
    if (options.since.isValid())
        result.cutoff = options.since.startOfDay();
    else if (!options.includeOlder && newestArchived.isValid())
        result.cutoff = newestArchived.addDays(-1);

    QHash<QString, RemoteFile> candidates;
    for (const RemoteFile& file : phoneFiles)
    {
        ++result.onPhone;
        const QString key = file.name.toLower();
        if (archived.contains(key) || candidates.contains(key))
            continue;
        if (result.cutoff.isValid() && file.modified.isValid() && file.modified < result.cutoff)
            continue;
        candidates.insert(key, file);
    }

    result.files = QVector<RemoteFile>(candidates.cbegin(), candidates.cend());
    std::sort(result.files.begin(), result.files.end(), [](const RemoteFile& a, const RemoteFile& b) {
        return a.modified != b.modified ? a.modified < b.modified : a.name < b.name;
    });
    for (const RemoteFile& file : result.files)
    {
        ++(isVideo(file.name) ? result.videos : result.photos);
        result.bytes += file.size;
    }

    result.folderDate = options.syncDate;
    if (!result.folderDate.isValid() && !result.files.isEmpty() && result.files.last().modified.isValid())
        result.folderDate = result.files.last().modified.date();
    if (!result.folderDate.isValid())
        result.folderDate = QDate::currentDate();
    result.destDir = QDir(archiveDir).filePath(result.folderDate.toString(Qt::ISODate));
    return result;
}

bool SyncEngine::finishFile(const QString& partPath, const QString& destPath, const RemoteFile& file,
                            quint64 written, QString* error)
{
    if (file.size > 0 && written != file.size)
    {
        QFile::remove(partPath);
        if (error)
            *error = QStringLiteral("Size mismatch: got %1 of %2 bytes").arg(written).arg(file.size);
        return false;
    }
    if (file.modified.isValid())
    {
        QFile part(partPath);
        if (part.open(QIODevice::ReadWrite))
            part.setFileTime(file.modified, QFileDevice::FileModificationTime);
    }
    QFile::remove(destPath);
    if (!QFile::rename(partPath, destPath))
    {
        QFile::remove(partPath);
        if (error)
            *error = QStringLiteral("Cannot rename %1").arg(partPath);
        return false;
    }
    return true;
}

SyncReport SyncEngine::run(const SyncOptions& options)
{
    m_cancel = false;
    SyncReport report;
    const auto cancelled = [this] { return m_cancel.load(); };

    emit stage(QStringLiteral("Connecting to %1").arg(options.deviceName));
    ComScope com;
    MtpDevice device;
    if (!device.open(options.deviceId, &report.error))
        return report;

    emit stage(QStringLiteral("Reading phone"));
    QVector<RemoteFile> phoneFiles;
    for (const QString& source : options.sources)
    {
        const QVector<QString> folders = device.findFolders(source);
        if (folders.isEmpty())
            emit message(QStringLiteral("Folder %1 not found on the phone").arg(source));
        for (const QString& folder : folders)
            phoneFiles += device.listFilesRecursive(folder, cancelled);
    }
    if (cancelled())
    {
        report.cancelled = true;
        return report;
    }

    emit stage(QStringLiteral("Comparing with archive"));
    const SyncPlan plan = SyncEngine::plan(options, phoneFiles);
    report.onPhone = plan.onPhone;
    report.cutoff = plan.cutoff;
    report.folderDate = plan.folderDate;
    report.destDir = plan.destDir;
    report.planned = plan.files.size();
    report.photos = plan.photos;
    report.videos = plan.videos;
    report.plannedBytes = plan.bytes;
    for (const RemoteFile& file : plan.files)
        report.plannedNames << file.name;

    if (options.dryRun || plan.files.isEmpty())
    {
        report.ok = true;
        return report;
    }

    if (!QDir().mkpath(report.destDir))
    {
        report.error = QStringLiteral("Cannot create %1").arg(QDir::toNativeSeparators(report.destDir));
        return report;
    }

    emit stage(QStringLiteral("Copying"));
    quint64 done = 0;
    for (int i = 0; i < plan.files.size(); ++i)
    {
        const RemoteFile& file = plan.files[i];
        emit fileStarted(i + 1, plan.files.size(), file.name);
        const QString dest = QDir(report.destDir).filePath(file.name);
        QString error;
        const bool ok = device.download(file, dest, [&](quint64 chunk) {
            done += chunk;
            emit bytesProgress(done, report.plannedBytes);
            return !cancelled();
        }, &error);

        if (cancelled())
        {
            report.cancelled = true;
            break;
        }
        if (ok)
        {
            ++report.copied;
            report.copiedBytes += file.size;
        }
        else
        {
            ++report.failed;
            emit message(QStringLiteral("Failed %1: %2").arg(file.name, error));
        }
    }

    report.ok = report.failed == 0 && !report.cancelled;
    if (report.copied == 0)
        QDir().rmdir(report.destDir);
    return report;
}
