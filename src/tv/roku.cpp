#include "roku.h"

#include <QNetworkReply>
#include <QNetworkProxy>
#include <QRegularExpression>
#include <QXmlStreamReader>
#include <utility>

namespace {
QUrl withPath(QUrl url, const QString &path) {
    url.setPath(path, QUrl::StrictMode);
    return url;
}

QString appPath(const QString &prefix, const QString &id) {
    return prefix + QString::fromLatin1(QUrl::toPercentEncoding(id));
}
}

RokuTv::RokuTv(const QString &host, QObject *parent) : NetworkTv(host, parent) {
    m_baseUrl.setScheme("http");
    m_baseUrl.setHost(m_host);
    m_baseUrl.setPort(8060);
    m_network.setProxy(QNetworkProxy::NoProxy);
}

void RokuTv::connectTv() {
    if (m_probing)
        return;
    m_probing = true;
    send(Request::DeviceInfo, "/query/device-info");
}

void RokuTv::pair() {
    // TvControl can already have started probing. Let that same reply finish pairing.
    m_pairing = true;
    connectTv();
}

void RokuTv::send(Request kind, const QString &path, Completion done) {
    QNetworkRequest request(withPath(m_baseUrl, path));
    request.setTransferTimeout(3000);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    if (kind == Request::Command)
        request.setHeader(QNetworkRequest::ContentTypeHeader, "application/x-www-form-urlencoded");
    QNetworkReply *reply = kind == Request::Command ? m_network.post(request, QByteArray()) : m_network.get(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply, kind, done] {
        reply->deleteLater();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const bool success = reply->error() == QNetworkReply::NoError && status >= 200 && status < 300;
        const bool probing = kind == Request::DeviceInfo;
        const bool pairing = probing && std::exchange(m_pairing, false);
        if (probing)
            m_probing = false;
        if (m_connected != success) {
            m_connected = success;
            emit connectedChanged();
        }
        if (!success) {
            const QString reason = status == 403 || status == 0
                ? tr("Could not control the Roku TV. Enable “Control by mobile apps” on the TV.")
                : tr("The Roku TV request failed (HTTP %1).").arg(status);
            if (done)
                done({false, reason});
            if (pairing)
                emit pairingFailed(reason);
            else
                emit failed(reason);
            return;
        }

        if (done)
            done(true);
        if (probing) {
            const QString mac = deviceMac(reply->readAll());
            if (!mac.isEmpty())
                emit macLearned(mac);
            if (pairing)
                emit paired({});
        } else if (kind == Request::Apps) {
            emit appsReady(parseApps(reply->readAll(), m_baseUrl));
        }
    });
}

QVariantList RokuTv::parseApps(const QByteArray &xml, const QUrl &baseUrl) {
    QVariantList apps;
    QXmlStreamReader reader(xml);
    if (!reader.readNextStartElement() || reader.name() != QStringLiteral("apps"))
        return {};

    while (reader.readNextStartElement()) {
        if (reader.name() != QStringLiteral("app")) {
            reader.skipCurrentElement();
            continue;
        }
        const QString id = reader.attributes().value("id").toString();
        const QString name = reader.readElementText();
        if (!id.isEmpty())
            apps << QVariantMap{{"id", id}, {"name", name},
                                {"icon", withPath(baseUrl, appPath("/query/icon/", id)).toString()}};
    }
    while (!reader.atEnd())
        reader.readNext();
    return reader.hasError() ? QVariantList() : apps;
}

QString RokuTv::deviceMac(const QByteArray &xml) {
    QXmlStreamReader reader(xml);
    if (!reader.readNextStartElement() || reader.name() != QStringLiteral("device-info"))
        return {};

    QString wifi, ethernet, networkType;
    while (reader.readNextStartElement()) {
        const QString name = reader.name().toString();
        if (name == "wifi-mac")
            wifi = reader.readElementText().trimmed().toLower();
        else if (name == "ethernet-mac")
            ethernet = reader.readElementText().trimmed().toLower();
        else if (name == "network-type")
            networkType = reader.readElementText().trimmed().toLower();
        else
            reader.skipCurrentElement();
    }
    while (!reader.atEnd())
        reader.readNext();
    if (reader.hasError())
        return {};

    static const QRegularExpression macPattern("^[0-9a-f]{2}(?::[0-9a-f]{2}){5}$");
    // Prefer the active interface since the TV may report both addresses.
    if (networkType == "ethernet")
        std::swap(wifi, ethernet);
    for (const auto &mac : {wifi, ethernet})
        if (mac != "00:00:00:00:00:00" && macPattern.match(mac).hasMatch())
            return mac;
    return {};
}

void RokuTv::press(const QString &button) { send(Request::Command, "/keypress/" + button); }
void RokuTv::powerOff() { press("PowerOff"); }
void RokuTv::powerOn() { press("PowerOn"); }
void RokuTv::volumeUp() { press("VolumeUp"); }
void RokuTv::volumeDown() { press("VolumeDown"); }
void RokuTv::mute() { press("VolumeMute"); }
void RokuTv::requestApps() { send(Request::Apps, "/query/apps"); }

void RokuTv::launchApp(const QString &id, Completion done) {
    if (id.isEmpty())
        done(false);
    else
        send(Request::Command, appPath("/launch/", id), std::move(done));
}

void RokuTv::switchInput(int hdmi, Completion done) {
    if (hdmi < 1 || hdmi > 4)
        done(false);
    else
        send(Request::Command, QString("/keypress/InputHDMI%1").arg(hdmi), std::move(done));
}

void RokuTv::key(const QString &name) {
    static const QHash<QString, QString> keys{
        {"up", "Up"}, {"down", "Down"}, {"left", "Left"}, {"right", "Right"},
        {"ok", "Select"}, {"back", "Back"}, {"home", "Home"},
        {"channelup", "ChannelUp"}, {"channeldown", "ChannelDown"}
    };
    const QString button = keys.value(name);
    if (!button.isEmpty())
        press(button);
}
