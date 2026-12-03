#pragma once

#include "syncengine.h"

#include <QDateTime>
#include <QHash>
#include <QObject>
#include <QPointer>

#include <functional>

class AppSettings;
class QFile;
class QTcpServer;
class QTcpSocket;
class QTimer;
class QUdpSocket;

constexpr quint16 kHttpPort = 8765;
constexpr quint16 kDiscoveryPort = 8766;

// Waits for the PhoneSync companion app: answers its discovery broadcast, pairs it, and
// receives the files it uploads. The phone starts every exchange; the PC only listens.
class WifiServer : public QObject
{
    Q_OBJECT
public:
    using OptionsProvider = std::function<SyncOptions(const DeviceInfo& phone)>;

    WifiServer(AppSettings& settings, OptionsProvider options, std::function<bool()> busy, QObject* parent = nullptr);
    ~WifiServer() override;

    bool start(QString* error);
    QString startPairing();
    void cancelPairing();
    bool sessionActive() const { return m_session.active; }
    QVector<DeviceInfo> onlinePhones() const;

signals:
    void paired(const QString& phoneName);
    void phonesChanged();
    // A paired phone with its app open came or went (it pings while open, says bye on Quit).
    void onlineChanged();
    void sessionStarted(const QString& deviceId, const QString& phoneName, int files, quint64 bytes, const QString& destDir);
    void fileStarted(int index, int total, const QString& name);
    void bytesProgress(quint64 done, quint64 total);
    void sessionFinished(const QString& phoneName, int copied, int failed, quint64 bytes, const QString& destDir);
    void log(const QString& text);

private:
    struct Connection
    {
        QByteArray buffer;
        bool headerDone = false;
        QByteArray method;
        QString path;
        QHash<QString, QString> query;
        QHash<QByteArray, QByteArray> headers;
        qint64 contentLength = 0;
        qint64 received = 0;
        QFile* upload = nullptr;
        QString uploadId;
        bool responded = false;
    };

    struct Session
    {
        bool active = false;
        QString id;
        DeviceInfo phone;
        SyncPlan plan;
        QHash<QString, int> wanted; // phone file id -> index in plan.files
        int started = 0;
        int copied = 0;
        int failed = 0;
        quint64 doneBytes = 0;
        quint64 copiedBytes = 0;
        QDateTime lastActivity;
    };

    void onNewConnection();
    void onReadyRead(QTcpSocket* socket);
    void onDatagram();
    bool parseHeader(Connection& c);
    void dispatch(QTcpSocket* socket, Connection& c);
    void beginUpload(QTcpSocket* socket, Connection& c);
    void finishUpload(QTcpSocket* socket, Connection& c);
    void respond(QTcpSocket* socket, Connection& c, int status, const QByteArray& json);
    bool authorize(const Connection& c, DeviceInfo* phone) const;
    QByteArray helloJson(const Connection& c) const;
    void endSession(bool timedOut);
    void markSeen(const DeviceInfo& phone);
    void markGone(const QString& deviceId);

    AppSettings& m_settings;
    OptionsProvider m_options;
    std::function<bool()> m_busy;
    QTcpServer* m_tcp = nullptr;
    QUdpSocket* m_udp = nullptr;
    QTimer* m_sessionWatch = nullptr;
    QHash<QTcpSocket*, Connection> m_connections;
    Session m_session;
    struct Presence
    {
        DeviceInfo phone;
        QDateTime lastSeen;
    };
    QVector<Presence> m_online;
    QString m_pairingCode;
    QDateTime m_pairingExpires;
};
