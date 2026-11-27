#include "cli.h"
#include "mainwindow.h"

#include <QApplication>
#include <QFile>
#include <QFont>
#include <QTimer>

#include <cstring>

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
    QApplication::setQuitOnLastWindowClosed(false);
    QApplication::setStyle(QStringLiteral("Fusion"));
    QFont font(QStringLiteral("Segoe UI Variable Text"));
    font.setPointSizeF(9.5);
    QApplication::setFont(font);

    QFile qss(QStringLiteral(":/style.qss"));
    if (qss.open(QIODevice::ReadOnly))
        app.setStyleSheet(QString::fromUtf8(qss.readAll()));

    MainWindow window;
    window.showNormal();
    window.raise();
    window.activateWindow();
    // Take the foreground while the console still holds it: once the console is hidden,
    // Windows refuses to hand focus over and the window lands behind or minimized.
    SetForegroundWindow(reinterpret_cast<HWND>(window.winId()));
    if (shot.isEmpty())
        dropOwnConsole();

    if (!shot.isEmpty())
    {
        QTimer::singleShot(25000, &window, [&window, shot] {
            window.grab().save(shot);
            QApplication::quit();
        });
    }
    return app.exec();
}
