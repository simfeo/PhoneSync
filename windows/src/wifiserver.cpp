#include "wifiserver.h"

#include "appsettings.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRandomGenerator>
#include <QSysInfo>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <QUdpSocket>
#include <QUrl>
#include <QUrlQuery>
#include <QUuid>

namespace
{
    constexpr qint64 kMaxJsonBody = 64ll * 1024 * 1024;
    constexpr qint64 kSessionIdleMs = 120000;
    // The phone pings every 30 s while its app is open; three missed pings mean it is gone.
    constexpr qint64 kPresenceMs = 95000;

    QByteArray json(const QJsonObject& o) { return QJsonDocument(o).toJson(QJsonDocument::Compact); }
    QByteArray error(const QString& text) { return json({ { QStringLiteral("error"), text } }); }

    QString phoneIdOf(const DeviceInfo& phone) { return phone.id.mid(int(qstrlen("wifi:"))); }

    QByteArray reason(int status)
    {
        switch (status)
        {
        case 200: return "OK";
        case 400: return "Bad Request";
        case 401: return "Unauthorized";
        case 403: return "Forbidden";
        case 404: return "Not Found";
        case 409: return "Conflict";
        case 413: return "Payload Too Large";
        default: return "Error";
        }
    }
}

WifiServer::WifiServer(AppSettings& settings, OptionsProvider options, std::function<bool()> busy, QObject* parent)
    : QObject(parent), m_settings(settings), m_options(std::move(options)), m_busy(std::move(busy))
{
    m_sessionWatch = new QTimer(this);
    m_sessionWatch->setInterval(10000);
    connect(m_sessionWatch, &QTimer::timeout, this, [this] {
        const QDateTime now = QDateTime::currentDateTime();
        if (m_session.active && m_session.lastActivity.msecsTo(now) > kSessionIdleMs)
            endSession(true);
        const qsizetype before = m_online.size();
        m_online.removeIf([&](const Presence& p) {
            return p.lastSeen.msecsTo(now) > kPresenceMs && !(m_session.active && m_session.phone.id == p.phone.id);
        });
        if (m_online.size() != before)
            emit onlineChanged();
    });
    m_sessionWatch->start();
}

WifiServer::~WifiServer()
{
    for (auto it = m_connections.begin(); it != m_connections.end(); ++it)
    {
        if (it->upload)
        {
            it->upload->remove();
            delete it->upload;
        }
    }
}

bool WifiServer::start(QString* errorText)
{
    m_tcp = new QTcpServer(this);
    if (!m_tcp->listen(QHostAddress::AnyIPv4, kHttpPort))
    {
        if (errorText)
            *errorText = tr("Cannot listen on port %1: %2").arg(kHttpPort).arg(m_tcp->errorString());
        return false;
    }
    connect(m_tcp, &QTcpServer::newConnection, this, &WifiServer::onNewConnection);

    m_udp = new QUdpSocket(this);
    if (!m_udp->bind(QHostAddress::AnyIPv4, kDiscoveryPort, QUdpSocket::ShareAddress))
    {
        if (errorText)
            *errorText = tr("Cannot listen for phones on UDP %1").arg(kDiscoveryPort);
        return false;
    }
    connect(m_udp, &QUdpSocket::readyRead, this, &WifiServer::onDatagram);
    return true;
}

QVector<DeviceInfo> WifiServer::onlinePhones() const
{
    QVector<DeviceInfo> phones;
    for (const Presence& p : m_online)
        phones << p.phone;
    return phones;
}

void WifiServer::markSeen(const DeviceInfo& phone)
{
    const QDateTime now = QDateTime::currentDateTime();
    for (Presence& p : m_online)
    {
        if (p.phone.id == phone.id)
        {
            p.lastSeen = now;
            if (p.phone.name != phone.name)
            {
                p.phone.name = phone.name;
                emit onlineChanged();
            }
            return;
        }
    }
    m_online.append({ phone, now });
    emit log(tr("%1 is online").arg(phone.name));
    emit onlineChanged();
}

void WifiServer::markGone(const QString& deviceId)
{
    for (qsizetype i = 0; i < m_online.size(); ++i)
    {
        if (m_online[i].phone.id == deviceId)
        {
            emit log(tr("%1 went offline").arg(m_online[i].phone.name));
            m_online.removeAt(i);
            emit onlineChanged();
            return;
        }
    }
}

QString WifiServer::startPairing()
{
    m_pairingCode = QString::number(QRandomGenerator::system()->bounded(100000, 1000000));
    m_pairingExpires = QDateTime::currentDateTime().addSecs(300);
    return m_pairingCode;
}

void WifiServer::cancelPairing()
{
    m_pairingCode.clear();
}

void WifiServer::onDatagram()
{
    while (m_udp->hasPendingDatagrams())
    {
        QByteArray data(int(m_udp->pendingDatagramSize()), Qt::Uninitialized);
        QHostAddress sender;
        quint16 port = 0;
        m_udp->readDatagram(data.data(), data.size(), &sender, &port);
        if (!data.startsWith("PHONESYNC_FIND_PC"))
            continue;
        const QByteArray reply = json({ { QStringLiteral("app"), QStringLiteral("phonesync-pc") },
                                        { QStringLiteral("v"), 1 },
                                        { QStringLiteral("id"), m_settings.pcId() },
                                        { QStringLiteral("name"), QSysInfo::machineHostName() },
                                        { QStringLiteral("port"), int(kHttpPort) } });
        m_udp->writeDatagram(reply, sender, port);
    }
}

void WifiServer::onNewConnection()
{
    while (QTcpSocket* socket = m_tcp->nextPendingConnection())
    {
        m_connections.insert(socket, Connection{});
        connect(socket, &QTcpSocket::readyRead, this, [this, socket] { onReadyRead(socket); });
        connect(socket, &QTcpSocket::disconnected, this, [this, socket] {
            auto it = m_connections.find(socket);
            if (it != m_connections.end())
            {
                if (it->upload)
                {
                    // The phone dropped mid-file: discard the partial copy, it will be offered again.
                    it->upload->remove();
                    delete it->upload;
                    ++m_session.failed;
                    emit log(tr("Upload of %1 interrupted").arg(it->uploadId));
                }
                m_connections.erase(it);
            }
            socket->deleteLater();
        });
    }
}

bool WifiServer::parseHeader(Connection& c)
{
    const int end = c.buffer.indexOf("\r\n\r\n");
    if (end < 0)
        return false;
    const QList<QByteArray> lines = c.buffer.left(end).split('\n');
    const QList<QByteArray> request = lines.value(0).trimmed().split(' ');
    c.method = request.value(0);
    const QUrl url(QString::fromLatin1(request.value(1)));
    c.path = url.path();
    for (const auto& item : QUrlQuery(url).queryItems(QUrl::FullyDecoded))
        c.query.insert(item.first, item.second);
    for (int i = 1; i < lines.size(); ++i)
    {
        const int colon = lines[i].indexOf(':');
        if (colon > 0)
            c.headers.insert(lines[i].left(colon).trimmed().toLower(), lines[i].mid(colon + 1).trimmed());
    }
    c.contentLength = c.headers.value("content-length").toLongLong();
    c.buffer.remove(0, end + 4);
    c.headerDone = true;
    return true;
}

void WifiServer::onReadyRead(QTcpSocket* socket)
{
    auto it = m_connections.find(socket);
    if (it == m_connections.end())
        return;
    Connection& c = *it;
    c.buffer += socket->readAll();
    if (c.responded)
    {
        c.buffer.clear();
        return;
    }

    if (!c.headerDone)
    {
        if (c.buffer.size() > 64 * 1024)
            return respond(socket, c, 400, error(QStringLiteral("header too large")));
        if (!parseHeader(c))
            return;
        if (c.method == "PUT" && c.path == QLatin1String("/api/upload"))
        {
            beginUpload(socket, c);
            if (c.responded)
                return;
        }
        else if (c.contentLength > kMaxJsonBody)
            return respond(socket, c, 413, error(QStringLiteral("body too large")));
    }

    if (c.upload)
    {
        const qint64 chunk = qMin<qint64>(c.buffer.size(), c.contentLength - c.received);
        if (c.upload->write(c.buffer.constData(), chunk) != chunk)
        {
            c.upload->remove();
            delete c.upload;
            c.upload = nullptr;
            ++m_session.failed;
            return respond(socket, c, 500, error(QStringLiteral("disk write failed")));
        }
        c.received += chunk;
        c.buffer.clear();
        m_session.doneBytes += quint64(chunk);
        m_session.lastActivity = QDateTime::currentDateTime();
        emit bytesProgress(m_session.doneBytes, m_session.plan.bytes);
        if (c.received >= c.contentLength)
            finishUpload(socket, c);
        return;
    }

    if (c.buffer.size() >= c.contentLength)
        dispatch(socket, c);
}

bool WifiServer::authorize(const Connection& c, DeviceInfo* phone) const
{
    const QString phoneId = QString::fromUtf8(c.headers.value("x-phonesync-phone"));
    const QString token = QString::fromUtf8(c.headers.value("x-phonesync-token"));
    if (phoneId.isEmpty() || token.isEmpty() || m_settings.phoneToken(phoneId) != token)
        return false;
    if (phone)
    {
        QString name = QUrl::fromPercentEncoding(c.headers.value("x-phonesync-name"));
        *phone = AppSettings::wifiDevice(phoneId, name.isEmpty() ? phoneId : name);
    }
    return true;
}

QByteArray WifiServer::helloJson(const Connection& c) const
{
    DeviceInfo phone;
    const bool paired = authorize(c, &phone);
    QJsonObject o{ { QStringLiteral("app"), QStringLiteral("phonesync-pc") },
                   { QStringLiteral("v"), 1 },
                   { QStringLiteral("id"), const_cast<AppSettings&>(m_settings).pcId() },
                   { QStringLiteral("name"), QSysInfo::machineHostName() },
                   { QStringLiteral("paired"), paired } };
    if (paired)
    {
        o.insert(QStringLiteral("paused"), !m_settings.phoneConnected(phoneIdOf(phone)));
        o.insert(QStringLiteral("paths"), QJsonArray::fromStringList(m_options(phone).sources));
    }
    return json(o);
}

void WifiServer::dispatch(QTcpSocket* socket, Connection& c)
{
    const QJsonObject body = QJsonDocument::fromJson(c.buffer.left(c.contentLength)).object();

    if (c.path == QLatin1String("/api/hello"))
    {
        DeviceInfo phone;
        if (authorize(c, &phone))
        {
            m_settings.setPhoneName(phoneIdOf(phone), phone.name);
            markSeen(phone);
        }
        return respond(socket, c, 200, helloJson(c));
    }

    if (c.method == "POST" && c.path == QLatin1String("/api/pair"))
    {
        const QString code = body.value(QStringLiteral("code")).toString().remove(QLatin1Char(' '));
        const QString phoneId = body.value(QStringLiteral("phoneId")).toString();
        const QString name = body.value(QStringLiteral("name")).toString();
        if (m_pairingCode.isEmpty() || QDateTime::currentDateTime() > m_pairingExpires || code != m_pairingCode || phoneId.isEmpty())
            return respond(socket, c, 403, error(QStringLiteral("wrong or expired code")));
        const QString token = QUuid::createUuid().toString(QUuid::Id128) + QUuid::createUuid().toString(QUuid::Id128);
        m_settings.setPhoneToken(phoneId, token);
        m_settings.setPhoneName(phoneId, name.isEmpty() ? phoneId : name);
        m_settings.setPhoneConnected(phoneId, true);
        m_pairingCode.clear();
        emit phonesChanged();
        emit log(tr("Paired with %1").arg(name));
        emit paired(name);
        return respond(socket, c, 200, json({ { QStringLiteral("token"), token },
                                              { QStringLiteral("id"), m_settings.pcId() },
                                              { QStringLiteral("name"), QSysInfo::machineHostName() } }));
    }

    DeviceInfo phone;
    if (!authorize(c, &phone))
        return respond(socket, c, 401, error(QStringLiteral("not paired")));

    if (c.method == "POST" && c.path == QLatin1String("/api/bye"))
    {
        if (m_session.active && m_session.phone.id == phone.id)
            endSession(false);
        markGone(phone.id);
        return respond(socket, c, 200, json({}));
    }

    if (c.method == "POST" && c.path == QLatin1String("/api/offer"))
    {
        const QString phoneId = phoneIdOf(phone);
        m_settings.setPhoneName(phoneId, phone.name);
        markSeen(phone);
        if (!m_settings.phoneConnected(phoneId))
            return respond(socket, c, 403, json({ { QStringLiteral("error"), QStringLiteral("paused") },
                                                  { QStringLiteral("paused"), true } }));
        if (m_busy() || (m_session.active && m_session.phone.id != phone.id))
            return respond(socket, c, 409, error(QStringLiteral("PC is busy with another sync")));
        if (m_session.active)
            endSession(false);

        QVector<RemoteFile> files;
        for (const QJsonValue& v : body.value(QStringLiteral("files")).toArray())
        {
            const QJsonObject f = v.toObject();
            RemoteFile file;
            file.objectId = f.value(QStringLiteral("id")).toString();
            file.name = QFileInfo(f.value(QStringLiteral("name")).toString()).fileName();
            file.size = quint64(f.value(QStringLiteral("size")).toDouble());
            const qint64 ms = qint64(f.value(QStringLiteral("modified")).toDouble());
            if (ms > 0)
                file.modified = QDateTime::fromMSecsSinceEpoch(ms);
            if (!file.objectId.isEmpty() && !file.name.isEmpty())
                files << file;
        }

        const SyncOptions options = m_options(phone);
        m_session = Session{};
        m_session.plan = SyncEngine::plan(options, files);
        QJsonArray want;
        for (int i = 0; i < m_session.plan.files.size(); ++i)
        {
            m_session.wanted.insert(m_session.plan.files[i].objectId, i);
            want.append(m_session.plan.files[i].objectId);
        }
        if (!m_session.plan.files.isEmpty() && !QDir().mkpath(m_session.plan.destDir))
            return respond(socket, c, 500, error(QStringLiteral("cannot create archive folder")));

        m_session.active = !m_session.plan.files.isEmpty();
        m_session.id = QUuid::createUuid().toString(QUuid::Id128);
        m_session.phone = phone;
        m_session.lastActivity = QDateTime::currentDateTime();
        emit log(tr("%1 offered %2 files, %3 new").arg(phone.name).arg(files.size()).arg(want.size()));
        if (m_session.active)
            emit sessionStarted(phone.id, phone.name, want.size(), m_session.plan.bytes, m_session.plan.destDir);

        const QString folder = QDir::toNativeSeparators(QDir(options.deviceFolder).filePath(m_session.plan.folderDate.toString(Qt::ISODate)));
        return respond(socket, c, 200, json({ { QStringLiteral("session"), m_session.id },
                                              { QStringLiteral("want"), want },
                                              { QStringLiteral("folder"), folder },
                                              { QStringLiteral("bytes"), double(m_session.plan.bytes) } }));
    }

    if (c.method == "POST" && c.path == QLatin1String("/api/done"))
    {
        if (!m_session.active || c.query.value(QStringLiteral("session")) != m_session.id)
            return respond(socket, c, 200, json({ { QStringLiteral("copied"), 0 } }));
        const int copied = m_session.copied;
        const int failed = m_session.failed;
        endSession(false);
        return respond(socket, c, 200, json({ { QStringLiteral("copied"), copied }, { QStringLiteral("failed"), failed } }));
    }

    respond(socket, c, 404, error(QStringLiteral("unknown endpoint")));
}

void WifiServer::beginUpload(QTcpSocket* socket, Connection& c)
{
    DeviceInfo phone;
    if (!authorize(c, &phone))
        return respond(socket, c, 401, error(QStringLiteral("not paired")));
    if (!m_session.active || c.query.value(QStringLiteral("session")) != m_session.id || m_session.phone.id != phone.id)
        return respond(socket, c, 409, error(QStringLiteral("no such sync session")));
    const QString id = c.query.value(QStringLiteral("id"));
    const auto wanted = m_session.wanted.constFind(id);
    if (wanted == m_session.wanted.constEnd())
        return respond(socket, c, 404, error(QStringLiteral("file not requested")));

    const RemoteFile& file = m_session.plan.files[*wanted];
    const QString part = QDir(m_session.plan.destDir).filePath(file.name) + QStringLiteral(".part");
    c.upload = new QFile(part);
    if (!c.upload->open(QIODevice::WriteOnly | QIODevice::Truncate))
    {
        delete c.upload;
        c.upload = nullptr;
        return respond(socket, c, 500, error(QStringLiteral("cannot create file")));
    }
    c.uploadId = id;
    emit fileStarted(++m_session.started, m_session.plan.files.size(), file.name);
    if (c.contentLength == 0)
        finishUpload(socket, c);
}

void WifiServer::finishUpload(QTcpSocket* socket, Connection& c)
{
    const RemoteFile& file = m_session.plan.files[m_session.wanted.value(c.uploadId)];
    const QString part = c.upload->fileName();
    c.upload->close();
    delete c.upload;
    c.upload = nullptr;

    QString errorText;
    if (SyncEngine::finishFile(part, QDir(m_session.plan.destDir).filePath(file.name), file, quint64(c.received), &errorText))
    {
        ++m_session.copied;
        m_session.copiedBytes += file.size;
        m_session.wanted.remove(c.uploadId);
        respond(socket, c, 200, json({}));
    }
    else
    {
        ++m_session.failed;
        emit log(tr("Failed %1: %2").arg(file.name, errorText));
        respond(socket, c, 500, error(errorText));
    }
}

void WifiServer::endSession(bool timedOut)
{
    if (!m_session.active)
        return;
    if (timedOut)
        emit log(tr("%1 stopped responding").arg(m_session.phone.name));
    const Session done = m_session;
    m_session = Session{};
    if (done.copied == 0)
        QDir().rmdir(done.plan.destDir);
    else
        m_settings.setPhoneLastSync(phoneIdOf(done.phone), QDateTime::currentDateTime());
    emit phonesChanged();
    emit sessionFinished(done.phone.name, done.copied, done.failed, done.copiedBytes, done.plan.destDir);
}

void WifiServer::respond(QTcpSocket* socket, Connection& c, int status, const QByteArray& body)
{
    c.responded = true;
    QByteArray head = "HTTP/1.1 " + QByteArray::number(status) + ' ' + reason(status) + "\r\n";
    head += "Content-Type: application/json\r\nContent-Length: " + QByteArray::number(body.size());
    head += "\r\nConnection: close\r\n\r\n";
    socket->write(head + body);
    socket->disconnectFromHost();
}
