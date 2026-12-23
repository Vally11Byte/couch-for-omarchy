#include "samsung.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkReply>
#include <QUrl>

#include <algorithm>
#include <memory>

SamsungTv::SamsungTv(const QString &host, QObject *parent) : NetworkTv(host, parent) {
    m_tilesIdle.setSingleShot(true);
    m_tilesIdle.setInterval(30000);
    // Closing it from this side does not come back as disconnected(), so what
    // was true of the old connection is cleared here: otherwise the next
    // command would go to a channel that is no longer open, and be lost.
    connect(&m_tilesIdle, &QTimer::timeout, this, [this] {
        m_tilesReady = false;
        m_tiles.close();
    });
    connect(&m_tiles, &WebSocket::textReceived, this, &SamsungTv::onTilesMessage);
    const auto tilesClosed = [this] {
        m_tilesReady = false;
        for (const auto &queued : std::exchange(m_tilesQueue, {}))
            queued(false);
    };
    connect(&m_tiles, &WebSocket::disconnected, this, tilesClosed);
    connect(&m_tiles, &WebSocket::failed, this, tilesClosed);
    m_idle.setSingleShot(true);
    m_idle.setInterval(5 * 60 * 1000);
    connect(&m_idle, &QTimer::timeout, this, [this] {
        m_authorized = false;
        m_socket.close();
        emit connectedChanged();
    });
    connect(&m_socket, &WebSocket::textReceived, this, &SamsungTv::onMessage);
    connect(&m_socket, &WebSocket::disconnected, this, [this] {
        m_authorized = false;
        emit connectedChanged();
    });
    connect(&m_socket, &WebSocket::failed, this, [this](const QString &reason) {
        m_authorized = false;
        for (const auto &queued : std::exchange(m_queue, {}))
            queued(false);
        if (m_pairing) {
            m_pairing = false;
            emit pairingFailed(reason);
        } else {
            emit failed(reason);
        }
        emit connectedChanged();
    });
}

// The sockets close as they are destroyed, after the queues their handlers
// empty: cut those handlers first, or quitting Couch crashes.
SamsungTv::~SamsungTv() {
    disconnect(&m_socket, nullptr, this, nullptr);
    disconnect(&m_tiles, nullptr, this, nullptr);
}

void SamsungTv::setCredentials(const QJsonObject &credentials) {
    m_token = credentials.value("token").toString();
}

QString SamsungTv::channelPath(const QString &token) {
    // The name shows in the TV's prompt and its list of allowed devices.
    QString path = "/api/v2/channels/samsung.remote.control?name=" + QString::fromLatin1(QByteArray("Couch").toBase64());
    if (!token.isEmpty())
        path += "&token=" + token;
    return path;
}

void SamsungTv::open() {
    if (m_socket.isOpen())
        return;
    QUrl url("wss://" + m_host + ":8002");
    const QString path = channelPath(m_token);
    url.setPath(path.section('?', 0, 0));
    url.setQuery(path.section('?', 1));
    m_socket.open(url);
}

void SamsungTv::connectTv() {
    open();
    // The MAC address for Wake-on-LAN, while the TV is on and answers.
    readInfo([](const QString &) {});
}

void SamsungTv::pair() {
    m_token.clear();
    m_pairing = true;
    m_socket.close();
    emit pairingPrompt(tr("On the TV, choose Allow for Couch."));
    open();
}

void SamsungTv::onMessage(const QByteArray &text) {
    const QJsonObject message = QJsonDocument::fromJson(text).object();
    const QString event = message.value("event").toString();
    if (event == "ms.channel.connect") {
        m_authorized = true;
        const QString token = message.value("data").toObject().value("token").toString();
        if (!token.isEmpty())
            m_token = token;
        if (m_pairing) {
            m_pairing = false;
            emit paired(QJsonObject{{"token", m_token}});
        }
        emit connectedChanged();
        for (const auto &queued : std::exchange(m_queue, {}))
            queued(true);
    } else if (event == "ms.channel.unauthorized" || event == "ms.channel.timeOut") {
        m_authorized = false;
        for (const auto &queued : std::exchange(m_queue, {}))
            queued(false);
        m_socket.close();
        if (m_pairing) {
            m_pairing = false;
            emit pairingFailed(event == "ms.channel.timeOut" ? tr("The TV did not answer in time.")
                                                            : tr("The TV refused Couch."));
        } else {
            emit failed(tr("The TV no longer accepts Couch; pair it again."));
        }
    } else if (event == "ed.installedApp.get") {
        const QVariantList apps = parseApps(message);
        for (const QVariant &app : apps)
            m_appTypes.insert(app.toMap().value("id").toString(), app.toMap().value("type").toInt());
        addApps(apps);
    }
}

void SamsungTv::queueCommand(WebSocket &socket, Queue &queue, bool ready, const QByteArray &message, Completion done) {
    if (ready || queue.size() >= 20) {
        const bool sent = ready && socket.sendText(message);
        if (done)
            done(sent);
        return;
    }
    auto pending = std::make_shared<bool>(true);
    queue.append([&socket, message, done, pending](bool connected) {
        if (!std::exchange(*pending, false))
            return;
        const bool sent = connected && socket.sendText(message);
        if (done)
            done(sent);
    });
    if (done)
        QTimer::singleShot(3500, this, [done, pending] {
            if (std::exchange(*pending, false))
                done(false);
        });
}

void SamsungTv::send(const QByteArray &message, Completion done) {
    m_idle.start();
    queueCommand(m_socket, m_queue, isConnected(), message, std::move(done));
    if (!isConnected())
        open();
}

QByteArray SamsungTv::keyMessage(const QString &key) {
    const QJsonObject params{{"Cmd", "Click"}, {"DataOfCmd", key}, {"Option", "false"}, {"TypeOfRemote", "SendRemoteKey"}};
    return QJsonDocument(QJsonObject{{"method", "ms.remote.control"}, {"params", params}}).toJson(QJsonDocument::Compact);
}

void SamsungTv::sendKey(const QString &key) {
    send(keyMessage(key));
}

QString SamsungTv::remoteKeyName(const QString &name) {
    static const QHash<QString, QString> keys{{"up", "KEY_UP"},     {"down", "KEY_DOWN"}, {"left", "KEY_LEFT"},
                                              {"right", "KEY_RIGHT"}, {"ok", "KEY_ENTER"}, {"back", "KEY_RETURN"},
                                              {"home", "KEY_HOME"}, {"channelup", "KEY_CHUP"},
                                              {"channeldown", "KEY_CHDOWN"}};
    if (name.size() == 1 && name.at(0) >= '0' && name.at(0) <= '9')
        return "KEY_" + name;
    return keys.value(name);
}

void SamsungTv::key(const QString &name) {
    const QString key = remoteKeyName(name);
    if (!key.isEmpty())
        sendKey(key);
}

void SamsungTv::readInfo(std::function<void(const QString &power)> done) {
    QNetworkRequest request(QUrl("http://" + m_host + ":8001/api/v2/"));
    request.setTransferTimeout(3000);
    QNetworkReply *reply = m_network.get(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply, done] {
        reply->deleteLater();
        const QJsonObject device = QJsonDocument::fromJson(reply->readAll()).object().value("device").toObject();
        const QString mac = device.value("wifiMac").toString();
        if (!mac.isEmpty())
            emit macLearned(mac);
        done(reply->error() == QNetworkReply::NoError ? device.value("PowerState").toString("on") : QString());
    });
}

// KEY_POWER toggles, so it is only sent when the TV says it is on.
void SamsungTv::powerOff() {
    QElapsedTimer since;
    since.start();
    shut(++m_powerRevision, since);
}

void SamsungTv::shut(quint64 revision, QElapsedTimer since) {
    if (revision != m_powerRevision || since.elapsed() > 10000)
        return;
    readInfo([this, revision, since](const QString &power) {
        if (revision != m_powerRevision)
            return;
        if (power != "on") {
            emit poweredOff();
        } else if (isConnected()) {
            send(keyMessage("KEY_POWER"), {});
            QTimer::singleShot(400, this, &SamsungTv::poweredOff); // to leave the PC
        } else {
            m_idle.start();
            open();
            QTimer::singleShot(300, this, [this, revision, since] { shut(revision, since); });
        }
    });
}

void SamsungTv::drop() {
    ++m_powerRevision;
    m_authorized = m_tilesReady = false;
    m_queue.clear();
    m_tilesQueue.clear();
    m_socket.drop();
    m_tiles.drop();
}

// A TV in network standby (its screen off, still on the network) wakes
// with KEY_POWER; one fully off needs Wake-on-LAN, which TvControl sends.
// Either may take a while, and the key switches a TV that is on off again:
// so it is only sent over an open connection, to a TV that just said it is
// in standby, and the TV is asked again until it is on.
void SamsungTv::powerOn() {
    QElapsedTimer since;
    since.start();
    m_silent = false;
    wake(++m_powerRevision, since);
}

void SamsungTv::wake(quint64 revision, QElapsedTimer since) {
    if (revision != m_powerRevision || since.elapsed() > 120000)
        return;
    readInfo([this, revision, since](const QString &power) {
        if (revision != m_powerRevision)
            return;
        if (power == "on") {
            emit poweredOn();
            return;
        }
        int next = 1000;
        const bool wasSilent = std::exchange(m_silent, power.isEmpty());
        if (power.isEmpty()) {
            // Going off, it leaves the network about 15 s later, and for up
            // to a minute hears nothing: call it until it answers.
            emit unreachable();
        } else if (power == "standby" && wasSilent) {
            next = 2500; // it may be coming on already, and the key would undo it
        } else if (power == "standby" && isConnected()) {
            sendKey("KEY_POWER");
            next = 6000; // it says standby for some seconds more
        } else if (power == "standby") {
            m_idle.start();
            open();
        }
        QTimer::singleShot(next, this, [this, revision, since] { wake(revision, since); });
    });
}

void SamsungTv::switchInput(int hdmi, Completion done) {
    const auto named = [this](const QString &source, Completion done) {
        sendTiles(tilesRequest("launch.extsource", QJsonObject{{"requestId", source}}), std::move(done));
    };
    if (!m_pcSource.isEmpty()) {
        named(m_pcSource, std::move(done));
        return;
    }
    if (hdmi < 1 || hdmi > 4) {
        send(keyMessage("KEY_HDMI"), std::move(done));
        return;
    }
    // Newer TVs take the HDMI keys and do nothing (seen on a 2022 QN90B),
    // but switch to an input by its name even when they do not list any.
    // Older ones have no channel for names, and follow the key.
    send(keyMessage(QString("KEY_HDMI%1").arg(hdmi)), [named, hdmi, done](SourceResult key) {
        named(QString("s/source.layer.hdmi@HDMI%1").arg(hdmi),
              [done, key](SourceResult name) { done(name.ok || key.ok); });
    });
}

QVariantList SamsungTv::parseApps(const QJsonObject &event) {
    QVariantList apps;
    for (const QJsonValue &value : event.value("data").toObject().value("data").toArray()) {
        const QJsonObject app = value.toObject();
        const QString id = app.value("appId").toString();
        if (id.isEmpty())
            continue;
        apps << QVariantMap{{"id", id}, {"name", app.value("name").toString()},
                            {"icon", app.value("icon").toString()}, {"type", app.value("app_type").toInt()}};
    }
    return apps;
}

QStringList SamsungTv::knownAppIds() {
    return {
        "3201907018807", "11101200001",   // Netflix
        "3201910019365", "3201512006785", // Prime Video
        "111299001912", "3201611010983",  // YouTube, YouTube Kids
        "3201901017640",                  // Disney+
        "3201807016597", "3201908019041", // Apple TV, Apple Music
        "3201606009684",                  // Spotify
        "3201512006963",                  // Plex
        "3201806016390",                  // DAZN
        "111399002034",                   // RaiPlay
        "3202004020744",                  // Mediaset Infinity
        "3201803015896",                  // NOW
        "3201710014981",                  // Paramount+
        "3202301029760",                  // Max
        "3201710014958",                  // Crunchyroll
        "3201511006428",                  // Rakuten TV
        "3201808016802",                  // Pluto TV
        "3201710015037",                  // Samsung TV Plus
        "3201702011851",                  // Steam Link
        "3202203026841",                  // Xbox
        "3202010022079",                  // Internet
    };
}

QVariantMap SamsungTv::appFromRest(const QByteArray &reply) {
    const QJsonObject app = QJsonDocument::fromJson(reply).object();
    const QString id = app.value("id").toString(), name = app.value("name").toString().trimmed();
    if (id.isEmpty() || name.isEmpty())
        return {};
    return {{"id", id}, {"name", name}, {"icon", QString()}, {"type", 2}};
}

void SamsungTv::requestApps() {
    m_found.clear();
    // Older TVs: the whole list on the remote-control channel.
    send(QJsonDocument(QJsonObject{{"method", "ms.channel.emit"},
                                   {"params", QJsonObject{{"event", "ed.installedApp.get"}, {"to", "host"}}}})
             .toJson(QJsonDocument::Compact));
    // Newer TVs: the home screen's apps on the quick-settings channel.
    sendTiles(tilesRequest("get.apptiles", {}));
    // And installed apps that are not on the home screen, one at a time.
    for (const QString &id : knownAppIds()) {
        QNetworkRequest request(QUrl("http://" + m_host + ":8001/api/v2/applications/" + id));
        request.setTransferTimeout(4000);
        QNetworkReply *reply = m_network.get(request);
        connect(reply, &QNetworkReply::finished, this, [this, reply] {
            reply->deleteLater();
            const QVariantMap app = reply->error() == QNetworkReply::NoError ? appFromRest(reply->readAll()) : QVariantMap();
            if (!app.isEmpty())
                addApps({app});
        });
    }
}

// Each source adds what it found; the list is offered again as it grows.
void SamsungTv::addApps(const QVariantList &apps) {
    bool changed = false;
    for (const QVariant &app : apps) {
        const QString id = app.toMap().value("id").toString();
        const bool known = std::any_of(m_found.cbegin(), m_found.cend(),
                                       [&id](const QVariant &entry) { return entry.toMap().value("id") == id; });
        if (id.isEmpty() || known)
            continue;
        m_found << app;
        changed = true;
    }
    if (!changed)
        return;
    std::sort(m_found.begin(), m_found.end(), [](const QVariant &a, const QVariant &b) {
        return a.toMap().value("name").toString().localeAwareCompare(b.toMap().value("name").toString()) < 0;
    });
    emit appsReady(m_found);
}

QByteArray SamsungTv::tilesRequest(const QString &request, const QJsonObject &params) {
    static int sequence = 0;
    const QJsonObject inner{{"version", "0.2"}, {"id", request}, {"seqId", QString::number(++sequence)}, {"params", params}};
    const QJsonObject data{{"event", "/sec/tv/appdata/mobilebff"},
                           {"to", "host"},
                           {"data", QString::fromUtf8(QJsonDocument(inner).toJson(QJsonDocument::Compact))}};
    return QJsonDocument(QJsonObject{{"method", "ms.channel.emit"}, {"params", data}}).toJson(QJsonDocument::Compact);
}

QVariantList SamsungTv::parseTiles(const QByteArray &message) {
    const QJsonObject object = QJsonDocument::fromJson(message).object();
    if (object.value("event").toString() != "/sec/tv/appdata/mobilebff")
        return {};
    QJsonValue data = object.value("data");
    if (data.isString())
        data = QJsonDocument::fromJson(data.toString().toUtf8()).object();
    if (data.toObject().value("id").toString() != "get.apptiles")
        return {};
    QVariantList apps;
    for (const QJsonValue &value : data.toObject().value("response").toArray()) {
        const QString tile = value.toObject().value("appId").toString();
        const QString name = value.toObject().value("title").toString().trimmed();
        if (tile.isEmpty() || name.isEmpty() || tile.startsWith("s/source.layer."))
            continue;
        const QString kind = tile.section('@', 0, 0), id = tile.section('@', 1);
        apps << QVariantMap{{"id", kind == "d/webapp" && !id.isEmpty() ? id : tile}, {"name", name},
                            {"icon", QString()}, {"type", 2}};
    }
    return apps;
}

void SamsungTv::sendTiles(const QByteArray &message, Completion done) {
    m_tilesIdle.start();
    queueCommand(m_tiles, m_tilesQueue, m_tilesReady, message, std::move(done));
    if (!m_tiles.isOpen()) {
        QUrl url("wss://" + m_host + ":8002/api/v2/channels/com.samsung.tv.mobilebff");
        url.setQuery("name=" + QString::fromLatin1(QByteArray("Couch").toBase64()));
        m_tiles.open(url);
    }
}

void SamsungTv::readCurrentSource() {
    sendTiles(tilesRequest("get.extsources", {}));
}

QString SamsungTv::currentSourceFrom(const QByteArray &message) {
    const QJsonObject object = QJsonDocument::fromJson(message).object();
    if (object.value("event").toString() != "/sec/tv/appdata/mobilebff")
        return {};
    QJsonValue data = object.value("data");
    if (data.isString())
        data = QJsonDocument::fromJson(data.toString().toUtf8()).object();
    if (data.toObject().value("id").toString() != "get.extsources")
        return {};
    for (const QJsonValue &value : data.toObject().value("response").toArray()) {
        const QJsonObject source = value.toObject();
        if (source.value("currentSource").toVariant().toString().toLower() == "true")
            return source.value("sourceId").toString();
    }
    return {};
}

void SamsungTv::onTilesMessage(const QByteArray &text) {
    const QString event = QJsonDocument::fromJson(text).object().value("event").toString();
    if (event == "ms.channel.ready") {
        m_tilesReady = true;
        for (const auto &queued : std::exchange(m_tilesQueue, {}))
            queued(true);
        return;
    }
    const QVariantList apps = parseTiles(text);
    if (!apps.isEmpty())
        addApps(apps);
    const QString source = currentSourceFrom(text);
    if (!source.isEmpty())
        emit currentSource(source);
}

void SamsungTv::launchApp(const QString &id, Completion done) {
    // A home-screen tile that is not a web app (Samsung TV Plus, live TV)
    // opens through the channel that listed it.
    if (id.contains('@')) {
        sendTiles(tilesRequest("launch.app", QJsonObject{{"requestId", id}}), std::move(done));
        return;
    }
    // A web app opens over REST on any Tizen TV; the remote-control channel
    // is the fallback.
    QNetworkRequest request(QUrl("http://" + m_host + ":8001/api/v2/applications/" + id));
    request.setTransferTimeout(3000);
    QNetworkReply *reply = m_network.post(request, QByteArray());
    connect(reply, &QNetworkReply::finished, this, [this, reply, id, done] {
        reply->deleteLater();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (reply->error() == QNetworkReply::NoError && status >= 200 && status < 300) {
            done(true);
            return;
        }
        // Type 2 apps open by deep link, the rest by a native launch.
        const QString action = m_appTypes.value(id, 2) == 2 ? "DEEP_LINK" : "NATIVE_LAUNCH";
        const QJsonObject data{{"appId", id}, {"action_type", action}};
        send(QJsonDocument(QJsonObject{{"method", "ms.channel.emit"},
                                      {"params", QJsonObject{{"event", "ed.apps.launch"}, {"to", "host"}, {"data", data}}}})
                 .toJson(QJsonDocument::Compact), done);
    });
}
