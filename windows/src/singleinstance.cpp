#include "singleinstance.h"

#include <QDeadlineTimer>
#include <QLocalServer>
#include <QLocalSocket>
#include <QThread>

#include <windows.h>

namespace
{
    constexpr wchar_t kMutexName[] = L"Local\\simfeo.PhoneSync.Instance";

    // Pipes are machine-wide, so the name carries the session to keep signed-in users apart.
    QString pipeName()
    {
        DWORD session = 0;
        ProcessIdToSessionId(GetCurrentProcessId(), &session);
        return QStringLiteral("simfeo.PhoneSync.Instance.%1").arg(session);
    }
}

SingleInstance::~SingleInstance()
{
    release();
}

bool SingleInstance::acquire()
{
    // The mutex decides who is first; the pipe only carries the request. Retrying covers an
    // instance that is still starting (no pipe yet) or just quitting (mutex about to go).
    const QDeadlineTimer deadline(5000);
    do
    {
        const HANDLE mutex = CreateMutexW(nullptr, FALSE, kMutexName);
        const DWORD result = GetLastError();
        if (mutex && result != ERROR_ALREADY_EXISTS)
        {
            m_mutex = mutex;
            m_server = new QLocalServer(this);
            connect(m_server, &QLocalServer::newConnection, this, [this] {
                while (QLocalSocket* client = m_server->nextPendingConnection())
                {
                    connect(client, &QLocalSocket::disconnected, client, &QObject::deleteLater);
                    emit activateRequested();
                    client->write("ok");
                    client->flush();
                }
            });
            m_server->listen(pipeName());
            return true;
        }
        if (mutex)
            CloseHandle(mutex);
        if (notifyRunning())
            return false;
        QThread::msleep(100);
    } while (!deadline.hasExpired());
    return false;
}

void SingleInstance::release()
{
    delete m_server;
    m_server = nullptr;
    if (m_mutex)
        CloseHandle(m_mutex);
    m_mutex = nullptr;
}

bool SingleInstance::notifyRunning()
{
    // Only the process the user just launched may hand over the foreground.
    AllowSetForegroundWindow(ASFW_ANY);
    QLocalSocket socket;
    socket.connectToServer(pipeName());
    if (!socket.waitForConnected(500))
        return false;
    // Stay alive until the window is up, or the foreground right is lost with this process.
    socket.waitForReadyRead(5000);
    return true;
}
