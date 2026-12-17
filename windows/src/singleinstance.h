#pragma once

#include <QObject>

class QLocalServer;

// One window per Windows session: a second launch asks the first to show itself and exits.
class SingleInstance : public QObject
{
    Q_OBJECT
public:
    using QObject::QObject;
    ~SingleInstance() override;

    // False when another instance is running; it has then been asked to come to the front.
    bool acquire();
    void release();

signals:
    void activateRequested();

private:
    static bool notifyRunning();

    void* m_mutex = nullptr;
    QLocalServer* m_server = nullptr;
};
