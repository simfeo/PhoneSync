#include "cli.h"
#include "mainwindow.h"
#include "singleinstance.h"

#include <QApplication>
#include <QFile>
#include <QFont>
#include <QLocale>
#include <QProcess>
#include <QTimer>
#include <QTranslator>

#include <cstring>
#include <memory>

#include <windows.h>

namespace
{
    // Hidden developer option: render the window to a PNG after a delay, then exit.
    QString screenshotPath(int argc, char** argv)
    {
        for (int i = 1; i + 1 < argc; ++i)
        {
            if (std::strcmp(argv[i], "--screenshot") == 0)
                return QString::fromLocal8Bit(argv[i + 1]);
        }
        return {};
    }

    bool wantsGui(int argc, char** argv)
    {
        if (argc <= 1)
            return true;
        for (int i = 1; i < argc; ++i)
        {
            if (std::strcmp(argv[i], "--gui") == 0 || std::strcmp(argv[i], "--screenshot") == 0)
                return true;
        }
        return false;
    }

    // The exe is a console app so the CLI behaves; when the console was created just for
    // a double-click launch, nobody else is attached to it and it can go away.
    void dropOwnConsole()
    {
        DWORD processes[2];
        if (GetConsoleProcessList(processes, 2) == 1)
        {
            ShowWindow(GetConsoleWindow(), SW_HIDE);
            FreeConsole();
        }
    }
}

int main(int argc, char** argv)
{
    if (!wantsGui(argc, argv))
    {
        QCoreApplication app(argc, argv);
        return runCli(argc, argv);
    }

    const QString shot = screenshotPath(argc, argv);

    // STA, because Qt's own OleInitialize on this thread needs it; device polling runs here too.
    ComScope com(true);
    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("PhoneSync"));
    QApplication::setApplicationVersion(QStringLiteral(PHONESYNC_VERSION));
    QApplication::setQuitOnLastWindowClosed(false);

    SingleInstance instance;
    if (shot.isEmpty() && !instance.acquire())
        return 0;

    // The app's own strings come from resources; Qt's (standard dialog buttons) from the
    // translations folder windeployqt puts next to the exe.
    // PHONESYNC_LANG=de etc. wins over the language chosen in About, for testing.
    QString forcedLanguage = qEnvironmentVariable("PHONESYNC_LANG");
    if (forcedLanguage.isEmpty())
        forcedLanguage = AppSettings().language();
    if (!forcedLanguage.isEmpty())
        QLocale::setDefault(QLocale(forcedLanguage));
    QTranslator appTranslator;
    QTranslator qtTranslator;
    if (appTranslator.load(QLocale(), QStringLiteral("phonesync"), QStringLiteral("_"), QStringLiteral(":/i18n")))
        QApplication::installTranslator(&appTranslator);
    if (qtTranslator.load(QLocale(), QStringLiteral("qt"), QStringLiteral("_"),
                          QApplication::applicationDirPath() + QStringLiteral("/translations")))
        QApplication::installTranslator(&qtTranslator);
    QApplication::setStyle(QStringLiteral("Fusion"));
    QFont font;
    // Segoe has no CJK glyphs; the rest are the Windows UI fonts for Japanese, Korean, Chinese.
    font.setFamilies({ QStringLiteral("Segoe UI Variable Text"), QStringLiteral("Segoe UI"), QStringLiteral("Yu Gothic UI"),
                       QStringLiteral("Malgun Gothic"), QStringLiteral("Microsoft YaHei UI") });
    font.setPointSizeF(9.5);
    QApplication::setFont(font);

    QFile qss(QStringLiteral(":/style.qss"));
    if (qss.open(QIODevice::ReadOnly))
        app.setStyleSheet(QString::fromUtf8(qss.readAll()));

    auto window = std::make_unique<MainWindow>();
    QObject::connect(&instance, &SingleInstance::activateRequested, window.get(), &MainWindow::bringToFront);
    window->showNormal();
    window->raise();
    window->activateWindow();
    // Take the foreground while the console still holds it: once the console is hidden,
    // Windows refuses to hand focus over and the window lands behind or minimized.
    SetForegroundWindow(reinterpret_cast<HWND>(window->winId()));
    if (shot.isEmpty())
        dropOwnConsole();

    if (!shot.isEmpty())
    {
        QTimer::singleShot(25000, window.get(), [&window, shot] {
            window->grab().save(shot);
            QApplication::quit();
        });
    }
    const int code = app.exec();
    // Free the Wi-Fi ports and the instance lock before a relaunch needs them.
    window.reset();
    instance.release();
    if (app.property("restartRequested").toBool())
        QProcess::startDetached(QApplication::applicationFilePath(), { QStringLiteral("--gui") });
    return code;
}
