#include "cli.h"

#include "appsettings.h"
#include "syncengine.h"
#include "wpd.h"

#include "argparse.h"

#include <QDir>

#include <cstdio>
#include <string>
#include <vector>

namespace
{
    void out(const QString& text)
    {
        std::printf("%s\n", text.toLocal8Bit().constData());
        std::fflush(stdout);
    }

    void err(const QString& text)
    {
        std::fprintf(stderr, "error: %s\n", text.toLocal8Bit().constData());
        std::fflush(stderr);
    }

    QString str(const std::string& s) { return QString::fromLocal8Bit(s.c_str()); }

    bool has(argparse::ArgumentsObject& args, const char* name) { return args.GetArg(name).GetArgumentExists(); }
}

int runCli(int argc, char** argv)
{
    auto parser = argparse::ArgumentParser("PhoneSync")
        .SetDescription("Copy new camera photos and videos from a phone (MTP) into a dated archive folder. "
                        "Run without arguments to open the GUI.");

    using argparse::ArgTypeCast;
    using argparse::CreateNamedArgument;
    parser.AddArgument(CreateNamedArgument("l", "list", 0).SetRequired(false).SetHelp("List connected devices and exit"));
    parser.AddArgument(CreateNamedArgument("d", "device", 1).SetRequired(false)
        .SetHelp("Part of the device name to sync; default is the only connected device"));
    parser.AddArgument(CreateNamedArgument("r", "root", 1).SetRequired(false).SetHelp("Archive root, e.g. D:\\Photos"));
    parser.AddArgument(CreateNamedArgument("f", "folder", 1).SetRequired(false)
        .SetHelp("Device folder under the root, e.g. DCIMS22"));
    parser.AddArgument(CreateNamedArgument("s", "source", argparse::kFromOneToInfiniteArgCount).SetRequired(false)
        .SetHelp("Phone folders to read, default DCIM/Camera"));
    parser.AddArgument(CreateNamedArgument("t", "date", 1).SetRequired(false)
        .SetHelp("Sync folder date as yyyy-MM-dd; default is the date of the newest new file"));
    parser.AddArgument(CreateNamedArgument("", "today", 0).SetRequired(false).SetHelp("Use today as the sync folder date"));
    parser.AddArgument(CreateNamedArgument("y", "yesterday", 0).SetRequired(false).SetHelp("Use yesterday as the sync folder date"));
    parser.AddArgument(CreateNamedArgument("", "since", 1).SetRequired(false)
        .SetHelp("Only files modified on or after yyyy-MM-dd; default is derived from the newest archived file"));
    parser.AddArgument(CreateNamedArgument("a", "all", 0).SetRequired(false)
        .SetHelp("Copy every file missing from the archive, however old"));
    parser.AddArgument(CreateNamedArgument("n", "dry-run", 0).SetRequired(false).SetHelp("Show what would be copied"));
    parser.AddArgument(CreateNamedArgument("v", "version", 0).SetRequired(false).SetHelp("Show version and license"));
    parser.AddArgument(CreateNamedArgument("", "remember", 0).SetRequired(false)
        .SetHelp("Save --root, --folder and --source as defaults"));

    std::vector<std::string> tokens(argv + 1, argv + argc);
    auto args = parser.ParseArgs(tokens);
    if (!args.IsArgValid())
    {
        err(str(args.GetErrorString()));
        out(str(parser.GetHelp(100)));
        return 2;
    }
    if (has(args, "version"))
    {
        out(QStringLiteral("PhoneSync " PHONESYNC_VERSION "\nCopyright 2026 simfeo\n"
                           "PolyForm Noncommercial License 1.0.0, https://github.com/simfeo/PhoneSync"));
        return 0;
    }
    if (has(args, "help"))
    {
        out(str(parser.GetHelp(100)));
        return 0;
    }

    ComScope com;
    const QVector<DeviceInfo> devices = wpd::listDevices();
    if (has(args, "list"))
    {
        if (devices.isEmpty())
            out(QStringLiteral("No phones connected over USB. Wi-Fi phones sync from the companion app."));
        for (const DeviceInfo& device : devices)
            out(device.name);
        return 0;
    }

    QVector<DeviceInfo> matches;
    const QString wanted = has(args, "device") ? str(args.GetAsString("device")) : QString();
    for (const DeviceInfo& device : devices)
    {
        if (wanted.isEmpty() || device.name.contains(wanted, Qt::CaseInsensitive))
            matches << device;
    }
    if (matches.isEmpty())
    {
        err(wanted.isEmpty() ? QStringLiteral("no phone connected") : QStringLiteral("no device matches \"%1\"").arg(wanted));
        return 3;
    }
    if (matches.size() > 1)
    {
        err(QStringLiteral("several devices match, pick one with --device:"));
        for (const DeviceInfo& device : matches)
            out(QStringLiteral("  ") + device.name);
        return 3;
    }

    AppSettings settings;
    DeviceInfo device = matches.first();
    device.serial = wpd::readSerial(device.id);
    SyncOptions options;
    options.deviceId = device.id;
    options.deviceName = device.name;
    options.archiveRoot = has(args, "root") ? str(args.GetAsString("root")) : settings.archiveRoot();
    options.deviceFolder = has(args, "folder") ? str(args.GetAsString("folder")) : settings.folderForDevice(device);
    options.sources = settings.sources();
    if (has(args, "source"))
    {
        options.sources.clear();
        for (const std::string& s : args.GetAsVecString("source"))
            options.sources << str(s);
    }

    if (has(args, "today"))
        options.syncDate = QDate::currentDate();
    if (has(args, "yesterday"))
        options.syncDate = QDate::currentDate().addDays(-1);
    if (has(args, "date"))
    {
        options.syncDate = QDate::fromString(str(args.GetAsString("date")), Qt::ISODate);
        if (!options.syncDate.isValid())
        {
            err(QStringLiteral("--date expects yyyy-MM-dd"));
            return 2;
        }
    }
    if (has(args, "since"))
    {
        options.since = QDate::fromString(str(args.GetAsString("since")), Qt::ISODate);
        if (!options.since.isValid())
        {
            err(QStringLiteral("--since expects yyyy-MM-dd"));
            return 2;
        }
    }
    options.includeOlder = has(args, "all");
    options.dryRun = has(args, "dry-run");

    if (has(args, "remember"))
    {
        settings.setArchiveRoot(options.archiveRoot);
        settings.setFolderForDevice(device, options.deviceFolder);
        settings.setSources(options.sources);
        out(QStringLiteral("Defaults saved to %1").arg(QDir::toNativeSeparators(settings.fileName())));
    }

    out(QStringLiteral("Device : %1").arg(device.name));
    out(QStringLiteral("Archive: %1").arg(QDir::toNativeSeparators(SyncEngine::deviceDir(options))));
    out(QStringLiteral("Sources: %1").arg(options.sources.join(QStringLiteral(", "))));

    SyncEngine engine;
    int lastPercent = -1;
    int currentIndex = 0, currentTotal = 0;
    QString currentName;
    QObject::connect(&engine, &SyncEngine::stage, [](const QString& text) { out(text + QStringLiteral("...")); });
    QObject::connect(&engine, &SyncEngine::message, [](const QString& text) { out(QStringLiteral("  ! ") + text); });
    QObject::connect(&engine, &SyncEngine::fileStarted, [&](int index, int total, const QString& name) {
        currentIndex = index;
        currentTotal = total;
        currentName = name;
        lastPercent = -1;
    });
    QObject::connect(&engine, &SyncEngine::bytesProgress, [&](quint64 done, quint64 total) {
        const int percent = total ? int(done * 100 / total) : 100;
        if (percent == lastPercent)
            return;
        lastPercent = percent;
        std::printf("\r  [%3d%%] %d/%d %-40s", percent, currentIndex, currentTotal, currentName.toLocal8Bit().constData());
        std::fflush(stdout);
    });

    const SyncReport report = engine.run(options);
    if (currentTotal > 0)
        std::printf("\n");

    if (!report.error.isEmpty())
    {
        err(report.error);
        return 4;
    }

    out(QStringLiteral("On phone: %1 files, cutoff: %2")
            .arg(report.onPhone)
            .arg(report.cutoff.isValid() ? report.cutoff.toString(QStringLiteral("yyyy-MM-dd HH:mm")) : QStringLiteral("none")));
    if (report.planned == 0)
    {
        out(QStringLiteral("Up to date, nothing new."));
        return 0;
    }

    if (options.dryRun)
    {
        for (const QString& name : report.plannedNames)
            out(QStringLiteral("  ") + name);
        out(QStringLiteral("Would copy %1 photos and %2 videos (%3) to %4")
                .arg(report.photos)
                .arg(report.videos)
                .arg(SyncEngine::formatBytes(report.plannedBytes), QDir::toNativeSeparators(report.destDir)));
        return 0;
    }

    out(QStringLiteral("Copied %1 of %2 files (%3) to %4")
            .arg(report.copied)
            .arg(report.planned)
            .arg(SyncEngine::formatBytes(report.copiedBytes), QDir::toNativeSeparators(report.destDir)));
    if (report.cancelled)
        out(QStringLiteral("Cancelled."));
    return report.ok ? 0 : 5;
}
