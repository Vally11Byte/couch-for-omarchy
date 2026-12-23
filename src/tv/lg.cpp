#include "lg.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <utility>
#include <memory>

namespace {
constexpr int requestTimeout = 5000;
constexpr int queueLimit = 20;

void sendJson(WebSocket &socket, const QJsonObject &message) {
    socket.sendText(QJsonDocument(message).toJson(QJsonDocument::Compact));
}
}

// The sockets close as they are destroyed, after what their handlers use:
// cut those handlers first, or quitting Couch can crash.
LgTv::~LgTv() {
    disconnect(&m_socket, nullptr, this, nullptr);
    disconnect(&m_pointer, nullptr, this, nullptr);
}

LgTv::LgTv(const QString &host, QObject *parent) : NetworkTv(host, parent) {
    m_idle.setSingleShot(true);
    m_idle.setInterval(5 * 60 * 1000);
    connect(&m_idle, &QTimer::timeout, this, &LgTv::close);

    m_connectTimeout.setSingleShot(true);
    connect(&m_connectTimeout, &QTimer::timeout, this, [this] {
        connectionFailed(tr("The LG TV did not answer in time."));
    });
    connect(&m_socket, &WebSocket::failed, this, [this] {
        connectionFailed(tr("Could not connect to the LG TV."));
    });
    connect(&m_socket, &WebSocket::disconnected, this, [this] {
        if (m_pairing || !m_authorized)
            connectionFailed(tr("The LG TV closed the connection."));
        else
            close();
    });
    connect(&m_socket, &WebSocket::connected, this, [this] {
        m_opening = false;
        m_connectTimeout.start(m_pairing ? 60000 : requestTimeout);
        sendJson(m_socket, registration(m_clientKey));
        if (m_pairing)
            emit pairingPrompt(tr("On the LG TV, accept the pairing request for Couch."));
    });
    connect(&m_socket, &WebSocket::textReceived, this, &LgTv::onMessage);

    m_pointerTimeout.setSingleShot(true);
    m_pointerTimeout.setInterval(requestTimeout);
    connect(&m_pointerTimeout, &QTimer::timeout, this, &LgTv::pointerFailed);
    connect(&m_pointer, &WebSocket::failed, this, &LgTv::pointerFailed);
    connect(&m_pointer, &WebSocket::disconnected, this, [this] {
        if (m_pointerPending)
            pointerFailed();
    });
    connect(&m_pointer, &WebSocket::connected, this, [this] {
        m_pointerTimeout.stop();
        m_pointerPending = false;
        sendButtons();
    });
}

QJsonObject LgTv::registration(const QString &clientKey) {
    // Keep the manifest identity stable so the TV recognizes a saved pairing.
    static const QJsonObject manifest{
        {"manifestVersion", 1}, {"appVersion", "1.0"},
        {"signed", QJsonObject{
            {"created", "20140509"}, {"appId", "com.lge.test"}, {"vendorId", "com.lge"},
            {"localizedAppNames", QJsonObject{{"", "Couch"}}},
            {"localizedVendorNames", QJsonObject{{"", "LG Electronics"}}},
            {"permissions", QJsonArray{
                "TEST_SECURE", "CONTROL_INPUT_TEXT", "CONTROL_MOUSE_AND_KEYBOARD", "READ_INSTALLED_APPS",
                "READ_LGE_SDX", "READ_NOTIFICATIONS", "SEARCH", "WRITE_SETTINGS", "WRITE_NOTIFICATION_ALERT",
                "CONTROL_POWER", "READ_CURRENT_CHANNEL", "READ_RUNNING_APPS", "READ_UPDATE_INFO",
                "UPDATE_FROM_REMOTE_APP", "READ_LGE_TV_INPUT_EVENTS", "READ_TV_CURRENT_TIME"
            }},
            {"serial", "2f930e2d2cfe083771f68e4fe7bb07"}
        }},
        {"permissions", QJsonArray{
            "LAUNCH", "LAUNCH_WEBAPP", "APP_TO_APP", "CLOSE", "TEST_OPEN", "TEST_PROTECTED",
            "CONTROL_AUDIO", "CONTROL_DISPLAY", "CONTROL_INPUT_JOYSTICK", "CONTROL_INPUT_MEDIA_RECORDING",
            "CONTROL_INPUT_MEDIA_PLAYBACK", "CONTROL_INPUT_TV", "CONTROL_POWER", "READ_APP_STATUS",
            "READ_CURRENT_CHANNEL", "READ_INPUT_DEVICE_LIST", "READ_NETWORK_STATE", "READ_RUNNING_APPS",
            "READ_TV_CHANNEL_LIST", "WRITE_NOTIFICATION_TOAST", "READ_POWER_STATE", "READ_COUNTRY_INFO",
            "READ_SETTINGS"
        }},
        {"signatures", QJsonArray{}}
    };
    QJsonObject payload{{"forcePairing", false}, {"pairingType", "PROMPT"}, {"manifest", manifest}};
    if (!clientKey.isEmpty())
        payload.insert("client-key", clientKey);
    return {{"type", "register"}, {"id", "register_0"}, {"payload", payload}};
}

QString LgTv::registrationKey(const QJsonObject &message) {
    if (message.value("type").toString() != "registered" || message.value("id").toString() != "register_0")
        return {};
    return message.value("payload").toObject().value("client-key").toString();
}

void LgTv::setCredentials(const QJsonObject &credentials) {
    m_clientKey = credentials.value("clientKey").toString();
}

void LgTv::open(bool secure) {
    m_secure = secure;
    m_opening = true;
    QUrl url;
    url.setHost(m_host);
    url.setScheme(secure ? "wss" : "ws");
    url.setPort(secure ? 3001 : 3000);
    m_connectTimeout.start(requestTimeout);
    m_socket.open(url);
}

void LgTv::connectTv() {
    if (!m_socket.isOpen() && !m_connectTimeout.isActive())
        open(true);
}

void LgTv::pair() {
    close();
    m_clientKey.clear();
    m_pairing = true;
    connectTv();
}

void LgTv::close() {
    const bool wasAuthorized = std::exchange(m_authorized, false);
    m_opening = false;
    m_idle.stop();
    m_connectTimeout.stop();
    m_pointerTimeout.stop();
    m_socket.close();
    m_pointer.close();
    m_responses.clear();
    m_commands.clear();
    m_buttons.clear();
    m_pointerPending = m_mutePending = m_toggleMute = false;
    if (wasAuthorized)
        emit connectedChanged();
}

void LgTv::connectionFailed(const QString &reason) {
    // Fall back only while opening the transport. A pairing refusal applies to both ports.
    if (m_secure && m_opening) {
        open(false);
        return;
    }
    const bool pairing = std::exchange(m_pairing, false);
    close();
    if (pairing)
        emit pairingFailed(reason);
    else
        emit failed(reason);
}

void LgTv::onMessage(const QByteArray &text) {
    const QJsonObject message = QJsonDocument::fromJson(text).object();
    const QString type = message.value("type").toString();
    const QString id = message.value("id").toString();
    const QJsonObject payload = message.value("payload").toObject();
    if (!m_authorized && id == "register_0") {
        const QString key = registrationKey(message);
        if (type == "registered" && (!key.isEmpty() || !m_clientKey.isEmpty())) {
            if (!key.isEmpty())
                m_clientKey = key;
            m_connectTimeout.stop();
            m_idle.start();
            m_authorized = true;
            emit connectedChanged();
            if (std::exchange(m_pairing, false))
                emit paired({{"clientKey", m_clientKey}});
            for (const auto &command : std::exchange(m_commands, {}))
                command();
        } else if (type == "error" || type == "registered" || payload.value("returnValue") == QJsonValue(false)) {
            connectionFailed(m_pairing ? tr("The LG TV refused pairing.")
                                       : tr("The LG TV rejected Couch’s pairing key. Pair it again."));
        }
        return;
    }

    if (!m_responses.contains(id) || (type != "response" && type != "error"))
        return;
    const auto response = m_responses.take(id);
    if (type == "error" || payload.value("returnValue") == QJsonValue(false)) {
        emit failed(tr("The LG TV rejected a command."));
        if (response)
            response({});
    } else if (response) {
        response(payload);
    }
}

void LgTv::runWhenConnected(std::function<void()> command) {
    if (isConnected()) {
        command();
        return;
    }
    if (m_commands.size() < queueLimit)
        m_commands.append(std::move(command));
    connectTv();
}

void LgTv::request(const QString &uri, const QJsonObject &payload, Response response) {
    runWhenConnected([this, uri, payload, response = std::move(response)] {
        m_idle.start();
        const QString id = QString::number(++m_requestId);
        m_responses.insert(id, response);
        QJsonObject message{{"type", "request"}, {"id", id}, {"uri", "ssap://" + uri}};
        if (!payload.isEmpty())
            message.insert("payload", payload);
        sendJson(m_socket, message);
        QTimer::singleShot(requestTimeout, this, [this, id] {
            if (!m_responses.contains(id))
                return;
            const auto response = m_responses.take(id);
            // Power-off can close the socket before a reply. The disconnect clears pending requests.
            emit failed(tr("The LG TV did not answer in time."));
            if (response)
                response({});
        });
    });
}

void LgTv::powerOff() { request("system/turnOff"); }
void LgTv::volumeUp() { request("audio/volumeUp"); }
void LgTv::volumeDown() { request("audio/volumeDown"); }

void LgTv::mute() {
    if (!m_mutePending && m_commands.size() >= queueLimit)
        return;
    // Read the TV's state because another remote may have changed it.
    m_toggleMute = !m_toggleMute;
    if (m_mutePending)
        return;
    m_mutePending = true;
    request("audio/getStatus", {}, [this](const QJsonObject &payload) {
        m_mutePending = false;
        const bool toggle = std::exchange(m_toggleMute, false);
        QJsonValue muted = payload.value("mute");
        if (!muted.isBool())
            muted = payload.value("volumeStatus").toObject().value("muteStatus");
        if (toggle && muted.isBool())
            request("audio/setMute", {{"mute", !muted.toBool()}});
    });
}

void LgTv::sourceRequest(const QString &uri, const QJsonObject &payload, Completion done) {
    auto pending = std::make_shared<Completion>(std::move(done));
    auto finish = [pending](bool ok) {
        if (auto callback = std::exchange(*pending, {}))
            callback(ok);
    };
    QTimer::singleShot(6000, this, [finish] { finish(false); });
    runWhenConnected([this, uri, payload, pending, finish] {
        if (*pending)
            request(uri, payload, [finish](const QJsonObject &response) {
                finish(response.value("returnValue").toBool());
            });
    });
}

void LgTv::launchApp(const QString &id, Completion done) {
    if (id.isEmpty())
        done(false);
    else
        sourceRequest("system.launcher/launch", {{"id", id}}, std::move(done));
}

QVariantList LgTv::parseApps(const QJsonObject &payload) {
    QVariantList apps;
    for (const auto &value : payload.value("launchPoints").toArray()) {
        const QJsonObject app = value.toObject();
        const QString id = app.value("id").toString();
        if (!id.isEmpty())
            apps << QVariantMap{{"id", id}, {"name", app.value("title").toString(id)},
                                {"icon", app.value("icon").toString()}};
    }
    return apps;
}

void LgTv::requestApps() {
    request("com.webos.applicationManager/listLaunchPoints", {}, [this](const QJsonObject &payload) {
        if (payload.value("launchPoints").isArray())
            emit appsReady(parseApps(payload));
    });
}

void LgTv::switchInput(int hdmi, Completion done) {
    if (hdmi < 1 || hdmi > 4)
        done(false);
    else
        sourceRequest("tv/switchInput", {{"inputId", QString("HDMI_%1").arg(hdmi)}}, std::move(done));
}

void LgTv::key(const QString &name) {
    static const QHash<QString, QByteArray> keys{
        {"up", "UP"}, {"down", "DOWN"}, {"left", "LEFT"}, {"right", "RIGHT"},
        {"ok", "ENTER"}, {"back", "BACK"}, {"home", "HOME"},
        {"channelup", "CHANNELUP"}, {"channeldown", "CHANNELDOWN"},
        {"0", "0"}, {"1", "1"}, {"2", "2"}, {"3", "3"}, {"4", "4"}, {"5", "5"}, {"6", "6"}, {"7", "7"}, {"8", "8"}, {"9", "9"}
    };
    const QByteArray button = keys.value(name);
    if (button.isEmpty() || m_buttons.size() >= queueLimit ||
        (!m_pointerPending && m_commands.size() >= queueLimit))
        return;
    m_buttons.append(button);
    if (m_pointerPending)
        return;
    if (m_pointer.isOpen()) {
        sendButtons();
        return;
    }
    m_pointerPending = true;
    request("com.webos.service.networkinput/getPointerInputSocket", {}, [this](const QJsonObject &payload) {
        QUrl url(payload.value("socketPath").toString());
        if (url.host().isEmpty() || (url.scheme() != "ws" && url.scheme() != "wss")) {
            pointerFailed();
            return;
        }
        // Some TVs report a stale interface address. The control socket already reached the TV.
        url.setHost(m_host);
        m_pointerTimeout.start();
        m_pointer.open(url);
    });
}

void LgTv::sendButtons() {
    m_idle.start();
    for (const auto &button : std::exchange(m_buttons, {}))
        m_pointer.sendText("type:button\nname:" + button + "\n\n");
}

void LgTv::pointerFailed() {
    m_pointerTimeout.stop();
    m_pointer.close();
    m_pointerPending = false;
    m_buttons.clear();
    emit failed(tr("Could not open the LG TV’s remote control connection."));
}
