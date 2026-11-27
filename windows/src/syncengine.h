#pragma once

#include "wpd.h"

#include <QDate>
#include <QObject>
#include <QStringList>

#include <atomic>

struct SyncOptions
{
    QString deviceId;
    QString deviceName;
    QString archiveRoot;
    QString deviceFolder;   // e.g. "DCIMS22", relative to archiveRoot
    QDate syncDate;         // folder name for new files; invalid means date of the newest new file
    QStringList sources;    // device paths, e.g. "DCIM/Camera"
    QDate since;            // explicit cutoff; invalid means "derive from the archive"
    bool includeOlder = false;
    bool dryRun = false;
};

// Which phone files are new and where they go. Shared by USB sync and Wi-Fi uploads.
struct SyncPlan
{
    QVector<RemoteFile> files;
    QDateTime cutoff;
    QDate folderDate;
    QString destDir;
    int onPhone = 0;
    int photos = 0;
    int videos = 0;
    quint64 bytes = 0;
};

struct SyncReport
{
    bool ok = false;
    bool cancelled = false;
    QString error;
    QString destDir;
    QDate folderDate;
    QDateTime cutoff;
    int onPhone = 0;
    int planned = 0;
    int photos = 0;
    int videos = 0;
    int copied = 0;
    int failed = 0;
    quint64 plannedBytes = 0;
    quint64 copiedBytes = 0;
    QStringList plannedNames;
};

struct LastSync
{
    QDate date;
    int files = 0;
};

class SyncEngine : public QObject
{
    Q_OBJECT
public:
    using QObject::QObject;

    // USB sync. Blocking; call from a worker thread in the GUI. Signals are safe cross-thread.
    SyncReport run(const SyncOptions& options);
    void cancel() { m_cancel = true; }

    static SyncPlan plan(const SyncOptions& options, const QVector<RemoteFile>& phoneFiles);
    // Moves a fully written .part file into place with the phone's timestamp.
    static bool finishFile(const QString& partPath, const QString& destPath, const RemoteFile& file,
                           quint64 written, QString* error);

    static QString deviceDir(const SyncOptions& options);
    static LastSync lastSync(const QString& deviceDir);
    static bool isVideo(const QString& name);
    static QString formatBytes(quint64 bytes);

signals:
    void stage(const QString& text);
    void message(const QString& text);
    void fileStarted(int index, int total, const QString& name);
    void bytesProgress(quint64 done, quint64 total);

private:
    std::atomic_bool m_cancel{ false };
};
