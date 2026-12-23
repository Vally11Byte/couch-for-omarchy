#include "tvcontrol.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHostAddress>
#include <QJsonDocument>
#include <QNetworkDatagram>
#include <QNetworkInterface>
#include <QNetworkReply>
#include <QTcpSocket>

#include <algorithm>
#include <QRegularExpression>
#include <QSaveFile>

#include "androidtv.h"
#include "lg.h"
#include "roku.h"
#include "samsung.h"

TvControl::TvControl(const QString &configPath, QObject *parent)
    : QObject(parent),
      m_configPath(configPath.isEmpty()
                       ? qEnvironmentVariable("XDG_CONFIG_HOME", QDir::homePath() + "/.config") + "/couch/tv.json"
                       : configPath) {
    connect(&m_cec, &Cec::readyChanged, this, &TvControl::changed);
    connect(&m_cec, &Cec::keyPressed, this, [this](const QString &key) {
        if (remoteControlsCouch())
            emit remoteKey(key);
    });
    m_discoverTimer.setSingleShot(true);
    m_discoverTimer.setInterval(4000);
    connect(&m_discoverTimer, &QTimer::timeout, this, &TvControl::discoveredChanged);
    connect(&m_ssdp, &QUdpSocket::readyRead, this, &TvControl::readDiscovery);
    load();
    // The adapter is looked for only when libcec's cec-client is installed.
    if (configPath.isEmpty())
        m_cec.start();
}

QString TvControl::tvName() const {
    const QString name = m_config.value("name").toString();
    if (!name.isEmpty())
        return name;
    static const QHash<QString, QString> names{
        {"samsung", "Samsung"}, {"lg", "LG"}, {"androidtv", "Google TV"}, {"roku", "Roku"}};
    return names.value(brand());
}

void TvControl::load() {
    QFile file(m_configPath);
    if (file.open(QIODevice::ReadOnly))
        m_config = QJsonDocument::fromJson(file.readAll()).object();
    if (!brand().isEmpty() && !host().isEmpty())
        useNetworkTv(makeNetworkTv(brand(), host()));
}

bool TvControl::save(const QJsonObject &config) {
    QDir().mkpath(QFileInfo(m_configPath).absolutePath());
    QSaveFile file(m_configPath);
    const QByteArray data = QJsonDocument(config).toJson();
    return file.open(QIODevice::WriteOnly) && file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner)
        && file.write(data) == data.size() && file.commit();
}

void TvControl::set(const QString &key, const QJsonValue &value) {
    if (m_config.value(key) == value)
        return;
    QJsonObject config = m_config;
    config.insert(key, value);
    if (!m_pairing && !save(config)) {
        emit changed();
        emit operationFailed(tr("Could not save TV settings"));
        return;
    }
    m_config = config;
    emit changed();
}

NetworkTv *TvControl::makeNetworkTv(const QString &brand, const QString &host) {
    // One line per brand.
    if (brand == "samsung") return new SamsungTv(host, this);
    if (brand == "lg") return new LgTv(host, this);
    if (brand == "androidtv") return new AndroidTv(host, this);
    if (brand == "roku") return new RokuTv(host, this);
    return nullptr;
}

void TvControl::useNetworkTv(NetworkTv *tv) {
    ++m_tvRevision;
    ++m_sourceRevision;
    m_sourcePending = false;
    setAppShown(false);
    if (m_tv) {
        m_tv->disconnect(this);
        m_tv->deleteLater();
    }
    m_tv = tv;
    m_apps.clear();
    emit appsChanged();
    if (!tv) {
        emit changed();
        return;
    }
    tv->setCredentials(m_config.value("credentials").toObject());
    connect(tv, &NetworkTv::connectedChanged, this, &TvControl::changed);
    connect(tv, &NetworkTv::unreachable, this, &TvControl::wakeOnLan);
    connect(tv, &NetworkTv::poweredOn, this, [this] {
        // A moment more, for it to take commands.
        QTimer::singleShot(3000, this, [this, revision = m_inputOnceOn] {
            if (m_tv && revision == m_sourceRevision && !m_tvAppShown && !m_sourcePending)
                returnToPc();
        });
    });
    connect(tv, &NetworkTv::macLearned, this, [this](const QString &mac) { set("mac", mac.toLower()); });
    tv->setPcSource(m_config.value("pcSource").toString());
    connect(tv, &NetworkTv::currentSource, this, [this, tv](const QString &source) {
        // Only an HDMI input, and only while the TV is not in its own app.
        const int hdmi = hdmiFromSource(source);
        if (hdmi == 0 || m_tvAppShown || source == m_config.value("pcSource").toString())
            return;
        set("pcSource", source);
        setHdmiInput(hdmi);
        tv->setPcSource(source);
        emit changed();
    });
    connect(tv, &NetworkTv::appsReady, this, [this](const QVariantList &apps) {
        m_apps = apps;
        emit appsChanged();
    });
    connect(tv, &NetworkTv::pairingPrompt, this, [this](const QString &message) {
        m_pairingMessage = message;
        emit pairingChanged();
    });
    connect(tv, &NetworkTv::paired, this, [this](const QJsonObject &credentials) {
        if (!m_pairing)
            return;
        m_pairing = false;
        QJsonObject config = m_config;
        config.insert("credentials", credentials);
        if (!save(config)) {
            m_pairingError = tr("Could not save TV settings");
            m_config = m_previousConfig;
            useNetworkTv(makeNetworkTv(brand(), host()));
            emit pairingChanged();
            return;
        }
        m_config = config;
        m_pairingError.clear();
        detectPcInput();
        emit pairingChanged();
        emit changed();
        refreshApps();
    });
    connect(tv, &NetworkTv::pairingFailed, this, [this](const QString &reason) {
        m_pairing = false;
        m_pairingError = reason;
        m_config = m_previousConfig;
        useNetworkTv(makeNetworkTv(brand(), host()));
        emit pairingChanged();
    });
    connect(tv, &NetworkTv::failed, this, [](const QString &reason) {
        qWarning("couch: TV: %s", qPrintable(reason));
    });
    emit changed();
    if (!m_pairing && (!m_config.value("credentials").toObject().isEmpty() || tv->brand() == "roku"))
        tv->connectTv();
}

// SSDP: one search per kind of TV, answered over unicast for a few seconds.
void TvControl::discover() {
    m_discovered.clear();
    if (m_ssdp.state() != QAbstractSocket::BoundState)
        m_ssdp.bind(QHostAddress::AnyIPv4, 0);
    for (const char *target : {"ssdp:all", "roku:ecp", "urn:samsung.com:device:RemoteControlReceiver:1",
                               "urn:lge-com:service:webos-second-screen:1", "urn:dial-multiscreen-org:service:dial:1"}) {
        const QByteArray search = QByteArray("M-SEARCH * HTTP/1.1\r\n"
                                             "HOST: 239.255.255.250:1900\r\n"
                                             "MAN: \"ssdp:discover\"\r\n"
                                             "MX: 2\r\n"
                                             "ST: ") + target + "\r\n\r\n";
        m_ssdp.writeDatagram(search, QHostAddress("239.255.255.250"), 1900);
    }
    m_discoverTimer.start();

    // Omarchy's firewall drops the TVs' answers to that search (they come
    // back unasked, from another address), so Couch also knocks on each
    // address of the local network at the ports TVs listen on. That only
    // makes outgoing connections, which the firewall lets through.
    ++m_probeRound;
    m_probing = 0;
    m_probeQueue.clear();
    m_openPorts.clear();
    for (const QNetworkInterface &interface : QNetworkInterface::allInterfaces()) {
        const auto flags = interface.flags();
        if (!flags.testFlag(QNetworkInterface::IsUp) || !flags.testFlag(QNetworkInterface::IsRunning)
            || flags.testFlag(QNetworkInterface::IsLoopBack) || interface.type() == QNetworkInterface::Virtual)
            continue;
        for (const QNetworkAddressEntry &entry : interface.addressEntries()) {
            if (entry.ip().protocol() != QAbstractSocket::IPv4Protocol)
                continue;
            for (const QString &host : lanHosts(entry.ip().toString(), entry.prefixLength()))
                for (int port : {8001, 8060, 3000, 6466})
                    m_probeQueue.append({host, port});
        }
    }
    probeNext();
    emit discoveredChanged();
}

QStringList TvControl::lanHosts(const QString &address, int prefixLength) {
    const QHostAddress own(address);
    if (own.protocol() != QAbstractSocket::IPv4Protocol || prefixLength < 8 || prefixLength > 30)
        return {};
    const int prefix = std::max(prefixLength, 24);
    const quint32 mask = ~((quint32(1) << (32 - prefix)) - 1);
    const quint32 network = own.toIPv4Address() & mask;
    const quint32 broadcast = network | ~mask;
    QStringList hosts;
    for (quint32 ip = network + 1; ip < broadcast; ++ip)
        if (ip != own.toIPv4Address())
            hosts << QHostAddress(ip).toString();
    return hosts;
}

QVariantMap TvControl::identifyTv(int port, const QByteArray &reply) {
    if (port == 8001) {
        const QJsonObject device = QJsonDocument::fromJson(reply).object().value("device").toObject();
        if (!device.value("type").toString().contains("Samsung"))
            return {};
        // The model tells the TV from a Samsung soundbar, which answers too.
        const QString name = device.value("name").toString().trimmed();
        const QString model = device.value("modelName").toString().trimmed();
        return {{"brand", "samsung"},
                {"label", model.isEmpty() ? name : name.isEmpty() ? model : name + " " + model}};
    }
    if (port == 8060) {
        if (!reply.contains("<device-info>"))
            return {};
        static const QRegularExpression name("<user-device-name>([^<]*)</user-device-name>");
        static const QRegularExpression model("<model-name>([^<]*)</model-name>");
        const QString text = QString::fromUtf8(reply);
        QString label = name.match(text).captured(1).trimmed();
        if (label.isEmpty())
            label = model.match(text).captured(1).trimmed();
        return {{"brand", "roku"}, {"label", label}};
    }
    return {};
}

void TvControl::probeNext() {
    // A few dozen at a time keeps it quick without a burst of sockets.
    while (m_probing < 48 && !m_probeQueue.isEmpty()) {
        const auto [host, port] = m_probeQueue.takeFirst();
        ++m_probing;
        auto *socket = new QTcpSocket(this);
        const int round = m_probeRound;
        const auto finish = [this, socket, round, host, port](bool open) {
            if (socket->property("done").toBool())
                return;
            socket->setProperty("done", true);
            socket->abort();
            socket->deleteLater();
            if (round != m_probeRound)
                return;
            --m_probing;
            if (open)
                portOpen(host, port);
            probeNext();
            if (!discovering())
                emit discoveredChanged();
        };
        connect(socket, &QTcpSocket::connected, this, [finish] { finish(true); });
        connect(socket, &QTcpSocket::errorOccurred, this, [finish] { finish(false); });
        // A missing address never answers; a closed port answers at once.
        QTimer::singleShot(600, socket, [finish] { finish(false); });
        socket->connectToHost(host, quint16(port));
    }
}

void TvControl::portOpen(const QString &host, int port) {
    auto &open = m_openPorts[host];
    open.insert(port);
    if (port == 8001 || port == 8060) {
        // Their web service says what they are.
        const QString url = port == 8001 ? "http://%1:8001/api/v2/" : "http://%1:8060/query/device-info";
        QNetworkRequest request{QUrl(url.arg(host))};
        request.setTransferTimeout(3000);
        QNetworkReply *reply = m_network.get(request);
        const int round = m_probeRound;
        ++m_probing;
        connect(reply, &QNetworkReply::finished, this, [this, reply, host, port, round] {
            reply->deleteLater();
            if (round != m_probeRound)
                return;
            --m_probing;
            const QVariantMap tv = identifyTv(port, reply->readAll());
            if (!tv.isEmpty())
                addDiscovered(tv.value("brand").toString(), host, tv.value("label").toString());
            if (!discovering())
                emit discoveredChanged();
        });
        return;
    }
    // LG webOS keeps 3000 and 3001 open, Google TV 6466 and 6467: one port
    // alone is too common to go by.
    if (port == 3000 || port == 6466) {
        m_probeQueue.prepend({host, port == 3000 ? 3001 : 6467});
        return;
    }
    if ((port == 3001 && open.contains(3000)) || (port == 6467 && open.contains(6466)))
        addDiscovered(port == 3001 ? "lg" : "androidtv", host);
}

QString TvControl::brandFromSsdp(const QByteArray &response) {
    const QByteArray text = response.toLower();
    if (text.contains("roku:ecp"))
        return "roku";
    if (text.contains("urn:samsung.com:device:remotecontrolreceiver") || (text.contains("samsung") && text.contains("tizen")))
        return "samsung";
    if (text.contains("webos") || text.contains("urn:lge-com:service:webos-second-screen"))
        return "lg";
    // Google TV and Android TV answer DIAL searches (for casting) with
    // their Android build in the server line.
    if (text.contains("urn:dial-multiscreen-org") && text.contains("android"))
        return "androidtv";
    return {};
}

void TvControl::readDiscovery() {
    while (m_ssdp.hasPendingDatagrams()) {
        const QNetworkDatagram datagram = m_ssdp.receiveDatagram();
        const QString brand = brandFromSsdp(datagram.data());
        if (brand.isEmpty())
            continue;
        addDiscovered(brand, QHostAddress(datagram.senderAddress().toIPv4Address()).toString());
    }
}

void TvControl::addDiscovered(const QString &brand, const QString &host, const QString &label) {
    static const QHash<QString, QString> names{
        {"samsung", "Samsung"}, {"lg", "LG"}, {"androidtv", "Google TV"}, {"roku", "Roku"}};
    const QString name = names.value(brand) + " · " + (label.isEmpty() ? host : label + " · " + host);
    for (QVariant &entry : m_discovered) {
        QVariantMap found = entry.toMap();
        if (found.value("host") != host)
            continue;
        // Found both ways: one entry, with the name the TV gave.
        if (!label.isEmpty()) {
            found["name"] = name;
            entry = found;
            emit discoveredChanged();
        }
        return;
    }
    m_discovered << QVariantMap{{"brand", brand}, {"host", host}, {"name", name}};
    emit discoveredChanged();
}

void TvControl::choose(const QString &brand, const QString &host) {
    static const QRegularExpression valid("^[A-Za-z0-9.:-]{1,253}$");
    if (!brands().contains(brand) || !valid.match(host).hasMatch())
        return;
    if (!m_pairing)
        m_previousConfig = m_config;
    // Another TV has the PC on an input of its own.
    if (host != this->host()) {
        m_config.remove("hdmi");
        m_config.remove("cableHdmi");
    }
    m_config.insert("brand", brand);
    m_config.insert("host", host);
    m_config.remove("credentials");
    m_config.remove("mac");
    m_config.remove("name");
    m_config.remove("pcSource");
    NetworkTv *tv = makeNetworkTv(brand, host);
    if (!tv) {
        m_pairingError = tr("This kind of TV is not supported yet.");
        emit pairingChanged();
        return;
    }
    m_pairing = true;
    m_pairingError.clear();
    m_pairingMessage = tr("Connecting to the TV…");
    useNetworkTv(tv);
    emit pairingChanged();
    const auto revision = m_tvRevision;
    tv->pair();
    // The MAC address, for turning the TV on later, while it is surely on.
    QTimer::singleShot(3000, this, [this, host, revision] {
        if (revision != m_tvRevision || host != this->host() || !mac().isEmpty())
            return;
        QFile arp("/proc/net/arp");
        if (arp.open(QIODevice::ReadOnly))
            if (const QString found = macFromArp(arp.readAll(), host); !found.isEmpty())
                set("mac", found);
    });
}

void TvControl::submitCode(const QString &code) {
    if (m_tv && m_pairing)
        m_tv->submitCode(code.trimmed());
}

void TvControl::cancelPairing() {
    if (!m_pairing)
        return;
    m_pairing = false;
    m_pairingError.clear();
    m_config = m_previousConfig;
    useNetworkTv(makeNetworkTv(brand(), host()));
    emit pairingChanged();
}

void TvControl::forget() {
    QJsonObject config = m_config;
    for (const char *key : {"brand", "host", "credentials", "mac", "name", "pcSource", "hdmi", "cableHdmi"})
        config.remove(key);
    if (!save(config)) {
        emit operationFailed(tr("Could not save TV settings"));
        return;
    }
    m_config = config;
    m_pairing = false;
    useNetworkTv(nullptr);
    emit pairingChanged();
}

QString TvControl::macFromArp(const QByteArray &arpTable, const QString &host) {
    // IP address, HW type, Flags, HW address, Mask, Device
    for (const QByteArray &line : arpTable.split('\n')) {
        const QList<QByteArray> fields = line.simplified().split(' ');
        if (fields.size() >= 4 && fields.at(0) == host.toUtf8() && fields.at(3) != "00:00:00:00:00:00")
            return QString::fromUtf8(fields.at(3)).toLower();
    }
    return {};
}

QByteArray TvControl::magicPacket(const QString &mac) {
    const QByteArray bytes = QByteArray::fromHex(QString(mac).remove(QRegularExpression("[^0-9A-Fa-f]")).toLatin1());
    if (bytes.size() != 6)
        return {};
    QByteArray packet(6, char(0xff));
    for (int i = 0; i < 16; ++i)
        packet += bytes;
    return packet;
}

void TvControl::wakeOnLan() {
    const QByteArray packet = magicPacket(mac());
    if (packet.isEmpty())
        return;
    QUdpSocket socket;
    socket.writeDatagram(packet, QHostAddress::Broadcast, 9);
    if (!host().isEmpty())
        socket.writeDatagram(packet, QHostAddress(host()), 9);
}

void TvControl::powerOn() {
    if (m_sourcePending)
        return;
    const auto revision = ++m_sourceRevision;
    if (cecReady()) {
        m_cec.powerOn();
        m_cec.activeSource();
        return;
    }
    if (!m_tv)
        return;
    wakeOnLan();
    m_tv->powerOn();
    // A TV that was off takes a while to listen; then it is asked for the
    // PC's input. A Samsung says when it is on (see useNetworkTv).
    m_inputOnceOn = revision;
    if (m_tv->supports(NetworkTv::SwitchInput) && m_tv->brand() != "samsung")
        QTimer::singleShot(10000, this, [this, revision] {
            if (m_tv && revision == m_sourceRevision && !m_tvAppShown && !m_sourcePending)
                returnToPc();
        });
}

void TvControl::powerOff() {
    ++m_sourceRevision;
    m_sourcePending = false;
    if (cecReady())
        m_cec.standby();
    else if (m_tv)
        m_tv->powerOff();
}

void TvControl::volumeUp() {
    if (m_tv && m_tv->supports(NetworkTv::Volume))
        m_tv->volumeUp();
    else if (cecReady())
        m_cec.volumeUp();
}

void TvControl::volumeDown() {
    if (m_tv && m_tv->supports(NetworkTv::Volume))
        m_tv->volumeDown();
    else if (cecReady())
        m_cec.volumeDown();
}

void TvControl::mute() {
    if (m_tv && m_tv->supports(NetworkTv::Volume))
        m_tv->mute();
    else if (cecReady())
        m_cec.mute();
}

void TvControl::cecSetUp() {
    m_cec.start();
    emit changed();
}

void TvControl::sendKey(const QString &name) {
    if (m_tv && m_tv->supports(NetworkTv::Keys))
        m_tv->key(name);
}

QString TvControl::keyName(int key, quint32 keysym) {
    // The kernel's codes for a remote's own keys, as xkbcommon passes them on:
    // 0x10081000 and the code. Its digits are not a keyboard's.
    static const QHash<quint32, QString> remote{{0x160, "ok"}, {0x192, "channelup"}, {0x193, "channeldown"}};
    if (keysym >= 0x10081200 && keysym <= 0x10081209)
        return QString::number(keysym - 0x10081200);
    if (keysym >= 0x10081000 && remote.contains(keysym - 0x10081000))
        return remote.value(keysym - 0x10081000);
    if (key >= Qt::Key_0 && key <= Qt::Key_9)
        return QString::number(key - Qt::Key_0);
    static const QHash<int, QString> names{
        {Qt::Key_Up, "up"}, {Qt::Key_Down, "down"}, {Qt::Key_Left, "left"}, {Qt::Key_Right, "right"},
        {Qt::Key_Return, "ok"}, {Qt::Key_Enter, "ok"}, {Qt::Key_Select, "ok"},
        {Qt::Key_Back, "back"}, {Qt::Key_Backspace, "back"},
        {Qt::Key_ChannelUp, "channelup"}, {Qt::Key_PageUp, "channelup"},
        {Qt::Key_ChannelDown, "channeldown"}, {Qt::Key_PageDown, "channeldown"}};
    return names.value(key);
}

void TvControl::refreshApps() {
    if (m_tv && m_tv->supports(NetworkTv::ListApps))
        m_tv->requestApps();
}

void TvControl::setAppShown(bool shown) {
    if (m_tvAppShown != shown) {
        m_tvAppShown = shown;
        emit tvAppShownChanged();
    }
}

void TvControl::launchApp(const QString &id) {
    if (m_sourcePending)
        return;
    const auto revision = ++m_sourceRevision;
    m_sourcePending = true;
    auto done = [this, revision](NetworkTv::SourceResult result) {
        if (revision != m_sourceRevision || !m_sourcePending)
            return;
        m_sourcePending = false;
        if (result.ok)
            setAppShown(true);
        const QString message = !result.ok && result.reason.isEmpty()
            ? tr("Could not open the TV app. Check the TV and try again.") : result.reason;
        emit sourceFinished(false, result.ok, message);
    };
    if (!canApps()) {
        done(false);
        return;
    }
    QTimer::singleShot(7000, this, [done] { done(false); });
    m_tv->launchApp(id, done);
}

void TvControl::returnToPc() {
    if (m_sourcePending)
        return;
    const auto revision = ++m_sourceRevision;
    m_sourcePending = true;
    auto done = [this, revision](NetworkTv::SourceResult result) {
        if (revision != m_sourceRevision || !m_sourcePending)
            return;
        m_sourcePending = false;
        if (result.ok)
            setAppShown(false);
        const QString message = !result.ok && result.reason.isEmpty()
            ? tr("Could not switch to the PC input. Try again.") : result.reason;
        emit sourceFinished(true, result.ok, message);
    };
    if (cecReady() && m_cec.activeSource()) {
        done(true);
    } else if (m_tv && m_tv->supports(NetworkTv::SwitchInput)) {
        QTimer::singleShot(7000, this, [done] { done(false); });
        detectPcInput();
        // The name the TV gave its input, unless another was chosen since.
        const QString source = m_config.value("pcSource").toString();
        m_tv->setPcSource(hdmiFromSource(source) == hdmiInput() ? source : QString());
        m_tv->switchInput(hdmiInput(), done);
    } else {
        done(false);
    }
}

void TvControl::learnPcInput() {
    detectPcInput();
    if (m_tv && !m_tvAppShown && !m_sourcePending && !cecReady())
        m_tv->readCurrentSource();
}

// Some TVs do not say which input they show (a 2022 QN90B answers with an
// empty list), but nearly all tell it to what is plugged in.
void TvControl::detectPcInput() {
    // An input the TV has named is used as it is.
    if (!m_tv || !m_config.value("pcSource").toString().isEmpty())
        return;
    QList<QPair<QString, QByteArray>> screens;
    const QDir drm("/sys/class/drm");
    for (const QString &connector : drm.entryList({"card*-*"}, QDir::Dirs)) {
        QFile edid(drm.filePath(connector + "/edid"));
        if (edid.open(QIODevice::ReadOnly))
            screens.append({connector.section('-', 1), edid.readAll()});
    }
    const int hdmi = hdmiFromScreens(screens, m_screen ? m_screen() : QString(), brand());
    // Applied once for each place the cable is in, so an input chosen by
    // hand stays until the cable moves.
    const int before = m_config.value("cableHdmi").toInt();
    if (hdmi == 0 || hdmi == before)
        return;
    const bool chosen = before == 0 && m_config.contains("hdmi");
    set("cableHdmi", hdmi);
    if (!chosen)
        setHdmiInput(hdmi);
}

int TvControl::hdmiFromEdid(const QByteArray &edid) {
    const auto byte = [&edid](int at) { return quint8(edid.at(at)); };
    for (int block = 128; block + 128 <= edid.size(); block += 128) {
        if (byte(block) != 0x02) // CTA-861, where HDMI keeps its data
            continue;
        const int end = block + qMin<int>(byte(block + 2), 127);
        for (int at = block + 4; at < end;) {
            const int length = byte(at) & 0x1f;
            if (at + length >= end)
                break;
            // HDMI's own data: 00-0C-03 backwards, then the address, whose
            // first digit is the TV's input, also through a receiver.
            if ((byte(at) >> 5) == 3 && length >= 5 && edid.mid(at + 1, 3) == QByteArray("\x03\x0c\x00", 3)) {
                const int input = byte(at + 4) >> 4;
                return input >= 1 && input <= 4 ? input : 0;
            }
            at += length + 1;
        }
    }
    return 0;
}

int TvControl::hdmiFromScreens(const QList<QPair<QString, QByteArray>> &screens, const QString &couchScreen,
                               const QString &brand) {
    // The maker, in the EDID as Samsung and LG sign theirs; Google TV and
    // Roku TVs come from many.
    static const QHash<QString, QByteArray> makers{{"samsung", QByteArray("\x4c\x2d", 2)},
                                                   {"lg", QByteArray("\x1e\x6d", 2)}};
    const QByteArray maker = makers.value(brand);
    QSet<int> found;
    for (const auto &[name, edid] : screens) {
        const int hdmi = hdmiFromEdid(edid);
        if (hdmi == 0 || (!maker.isEmpty() && edid.mid(8, 2) != maker))
            continue;
        if (name == couchScreen)
            return hdmi;
        found.insert(hdmi);
    }
    return found.size() == 1 ? *found.cbegin() : 0;
}

int TvControl::hdmiFromSource(const QString &source) {
    static const QRegularExpression hdmi("hdmi@HDMI(\\d)", QRegularExpression::CaseInsensitiveOption);
    const int number = hdmi.match(source).captured(1).toInt();
    return number >= 1 && number <= 4 ? number : 0;
}

// Just awake, the PC has no network for a few seconds, and what is sent to
// the TV goes nowhere: wait for an address first, for half a minute at most.
void TvControl::wakeWithPc() {
    if (cecReady() || !m_tv || m_pairing) {
        powerOn();
        return;
    }
    const auto addresses = QNetworkInterface::allAddresses();
    const bool network = std::any_of(addresses.cbegin(), addresses.cend(), [](const QHostAddress &address) {
        return address.protocol() == QAbstractSocket::IPv4Protocol && !address.isLoopback() && !address.isLinkLocal();
    });
    if (!network && ++m_wakeTries < 60) {
        QTimer::singleShot(500, this, [this, tries = m_wakeTries] {
            if (tries == m_wakeTries)
                wakeWithPc();
        });
        return;
    }
    // The connections from before the sleep look open and lead nowhere.
    useNetworkTv(makeNetworkTv(brand(), host()));
    powerOn();
    // One of these packets alone is easily lost, and more do no harm.
    for (int delay : {2000, 5000})
        QTimer::singleShot(delay, this, &TvControl::wakeOnLan);
}

void TvControl::offThen(std::function<void()> sleep) {
    if (m_offForSleep)
        return; // already on its way
    if (!offOnSleep() || cecReady() || !m_tv || m_pairing || !canPowerOff()) {
        sleep();
        return;
    }
    m_offForSleep = true;
    auto *once = new QTimer(this);
    once->setSingleShot(true);
    connect(once, &QTimer::timeout, this, [this, once, sleep = std::move(sleep)] {
        once->deleteLater();
        sleep();
        // Had the PC not slept after all, the next time counts again.
        QTimer::singleShot(20000, this, [this] { m_offForSleep = false; });
    });
    connect(m_tv, &NetworkTv::poweredOff, once, [once] { once->start(0); });
    // The others do not say when: time for a request to arrive.
    once->start(m_tv->brand() == "samsung" ? 8000 : 2000);
    powerOff();
}

void TvControl::sleeping(bool before) {
    ++m_wakeTries; // ends a wait still going on
    if (!before) {
        m_offForSleep = false;
        // What could not leave before the sleep would arrive now, and turn
        // off a TV that is coming back on.
        if (m_tv && !m_pairing) {
            m_tv->drop();
            useNetworkTv(makeNetworkTv(brand(), host()));
        }
    }
    if (before) {
        // For a sleep Couch did not start: it arrives if it is quick.
        if (offOnSleep() && !m_offForSleep)
            powerOff();
    } else if (powerWithPc()) {
        m_wakeTries = 0;
        wakeWithPc();
    }
}

void TvControl::sessionStarted() {
    if (powerWithPc())
        powerOn();
}
