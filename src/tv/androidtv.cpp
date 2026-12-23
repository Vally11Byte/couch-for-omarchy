#include "androidtv.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QJsonObject>
#include <QProcess>
#include <QSslCertificate>
#include <QSslConfiguration>
#include <QSslKey>
#include <QStandardPaths>

namespace {
// polo.proto: the pairing envelope and its parts.
enum Outer { ProtocolVersion = 1, Status = 2, PairingRequest = 10, PairingRequestAck = 11, Options = 20,
             Configuration = 30, ConfigurationAck = 31, Secret = 40, SecretAck = 41 };
const int StatusOk = 200;
const int Hexadecimal = 3, RoleInput = 1, SymbolLength = 6;
// remotemessage.proto
enum Remote { Configure = 1, SetActive = 2, Error = 3, PingRequest = 8, PingResponse = 9, KeyInject = 10,
              Start = 40, AppLink = 90 };
const int Short = 3;
// What Couch tells the TV about itself; the TV expects these fields.
const int Features = 622;

QByteArray encoding() {
    return AndroidTv::field(1, Hexadecimal) + AndroidTv::field(2, SymbolLength);
}

QByteArray outer(int number, const QByteArray &body) {
    return AndroidTv::field(ProtocolVersion, 2) + AndroidTv::field(Status, StatusOk) + AndroidTv::field(number, body);
}

// One DER element at `at`: its tag, and where its contents start and end.
bool element(const QByteArray &der, int at, int *tag, int *start, int *end) {
    if (at + 2 > der.size())
        return false;
    *tag = quint8(der.at(at));
    int length = quint8(der.at(at + 1));
    int head = 2;
    if (length & 0x80) {
        const int bytes = length & 0x7f;
        if (bytes < 1 || bytes > 4 || at + 2 + bytes > der.size())
            return false;
        length = 0;
        for (int i = 0; i < bytes; ++i)
            length = (length << 8) | quint8(der.at(at + 2 + i));
        head += bytes;
    }
    *start = at + head;
    *end = *start + length;
    return length >= 0 && *end <= der.size();
}

// The contents of the children of the element at `at`, in order.
QList<QPair<int, QPair<int, int>>> derChildren(const QByteArray &der, int start, int end) {
    QList<QPair<int, QPair<int, int>>> list;
    int at = start, tag, from, to;
    while (at < end && element(der, at, &tag, &from, &to)) {
        list.append({tag, {from, to}});
        at = to;
    }
    return list;
}

QByteArray stripZeros(QByteArray number) {
    while (number.size() > 1 && number.at(0) == 0)
        number.remove(0, 1);
    return number;
}
}

AndroidTv::AndroidTv(const QString &host, QObject *parent, const QString &dataDirectory)
    : NetworkTv(host, parent),
      m_directory(dataDirectory.isEmpty()
                      ? qEnvironmentVariable("XDG_DATA_HOME", QDir::homePath() + "/.local/share") + "/couch/androidtv"
                      : dataDirectory) {
    connect(&m_pairing, &QSslSocket::readyRead, this, &AndroidTv::onPairingData);
    connect(&m_pairing, &QSslSocket::encrypted, this, [this] {
        sendPairing(outer(PairingRequest, field(1, QByteArray("Couch")) + field(2, QByteArray("Couch"))));
    });
    m_pairingDeadline.setSingleShot(true);
    connect(&m_pairingDeadline, &QTimer::timeout, this, [this] {
        failPairing(tr("The Google TV pairing timed out."));
    });
    connect(&m_pairing, &QSslSocket::errorOccurred, this, [this](QAbstractSocket::SocketError) {
        failPairing(tr("Could not reach the TV: %1").arg(m_pairing.errorString()));
    });
    connect(&m_pairing, &QSslSocket::disconnected, this, [this] {
        failPairing(tr("The TV disconnected during pairing."));
    });
    connect(&m_remote, &QSslSocket::readyRead, this, &AndroidTv::onRemoteData);
    connect(&m_remote, &QSslSocket::disconnected, this, [this] {
        m_remoteReady = false;
        emit connectedChanged();
        if (m_wantRemote)
            m_retry.start();
    });
    connect(&m_remote, &QSslSocket::errorOccurred, this, [this](QAbstractSocket::SocketError) {
        if (m_remote.state() != QAbstractSocket::ConnectedState && m_wantRemote)
            m_retry.start();
    });
    m_retry.setSingleShot(true);
    m_retry.setInterval(15000);
    connect(&m_retry, &QTimer::timeout, this, &AndroidTv::openRemote);
}

void AndroidTv::setCredentials(const QJsonObject &credentials) {
    Q_UNUSED(credentials) // the certificate lives in m_directory
}

void AndroidTv::configure(QSslSocket &socket) {
    QSslConfiguration config = socket.sslConfiguration();
    QFile certificate(certificatePath()), key(keyPath());
    if (certificate.open(QIODevice::ReadOnly) && key.open(QIODevice::ReadOnly)) {
        config.setLocalCertificate(QSslCertificate(certificate.readAll(), QSsl::Pem));
        config.setPrivateKey(QSslKey(key.readAll(), QSsl::Rsa, QSsl::Pem));
    }
    // The TV's certificate is its own; pairing is what makes it trusted.
    config.setPeerVerifyMode(QSslSocket::VerifyNone);
    socket.setSslConfiguration(config);
}

void AndroidTv::makeCertificate(std::function<void()> then) {
    if (QFile::exists(certificatePath()) && QFile::exists(keyPath())) {
        then();
        return;
    }
    if (QStandardPaths::findExecutable("openssl").isEmpty()) {
        failPairing(tr("Pairing with a Google TV needs openssl."));
        return;
    }
    QDir().mkpath(m_directory);
    QFile::setPermissions(m_directory, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
    auto *process = new QProcess(this);
    connect(process, &QProcess::finished, this, [this, process, then](int code) {
        process->deleteLater();
        QFile::setPermissions(keyPath(), QFileDevice::ReadOwner | QFileDevice::WriteOwner);
        if (code != 0 || !QFile::exists(certificatePath())) {
            failPairing(tr("Could not make Couch's certificate for the TV."));
            return;
        }
        if (m_pairingActive)
            then();
    });
    connect(process, &QProcess::errorOccurred, this, [this, process](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            process->deleteLater();
            failPairing(tr("Could not make Couch's certificate for the TV."));
        }
    });
    QTimer::singleShot(8000, process, [process] { process->kill(); });
    process->start("openssl", {"req", "-x509", "-newkey", "rsa:2048", "-nodes", "-days", "3650", "-subj",
                               "/CN=Couch", "-keyout", keyPath(), "-out", certificatePath()});
}

void AndroidTv::failPairing(const QString &message) {
    if (!std::exchange(m_pairingActive, false))
        return;
    m_pairingDeadline.stop();
    m_awaitingCode = false;
    m_pairing.abort();
    emit pairingFailed(message);
}

void AndroidTv::pair() {
    m_pairingActive = true;
    m_pairingDeadline.start(10000);
    m_awaitingCode = false;
    m_wantRemote = false;
    m_remote.abort();
    emit pairingPrompt(tr("Connecting to the TV…"));
    makeCertificate([this] {
        m_pairingDeadline.start(10000);
        m_pairingBuffer.clear();
        configure(m_pairing);
        m_pairing.connectToHostEncrypted(m_host, 6467);
    });
}

void AndroidTv::sendPairing(const QByteArray &body) {
    m_pairingDeadline.start(10000);
    m_pairing.write(varint(body.size()) + body);
}

void AndroidTv::onPairingData() {
    m_pairingBuffer += m_pairing.readAll();
    QByteArray message;
    while (takeMessage(&m_pairingBuffer, &message)) {
        int status = 0;
        QList<int> parts;
        for (const Field &f : parse(message)) {
            if (f.number == Status)
                status = int(f.value);
            else
                parts << f.number;
        }
        if (status != StatusOk) {
            failPairing(status == 402 ? tr("Wrong code. Try again.") : tr("The TV refused the pairing."));
            return;
        }
        if (parts.contains(PairingRequestAck)) {
            sendPairing(outer(Options, field(1, encoding()) + field(3, RoleInput)));
        } else if (parts.contains(Options)) {
            sendPairing(outer(Configuration, field(1, encoding()) + field(2, RoleInput)));
        } else if (parts.contains(ConfigurationAck)) {
            m_pairingDeadline.start(60000);
            m_awaitingCode = true;
            emit pairingPrompt(tr("Type the code shown on the TV."));
        } else if (parts.contains(SecretAck)) {
            m_pairingActive = false;
            m_pairingDeadline.stop();
            m_awaitingCode = false;
            m_pairing.disconnectFromHost();
            emit paired(QJsonObject{{"certificate", certificatePath()}});
            connectTv();
        }
    }
}

void AndroidTv::submitCode(const QString &code) {
    if (!m_awaitingCode)
        return;
    QFile certificate(certificatePath());
    if (!certificate.open(QIODevice::ReadOnly))
        return;
    const QByteArray client = QSslCertificate(certificate.readAll(), QSsl::Pem).toDer();
    const QByteArray secret = pairingSecret(client, m_pairing.peerCertificate().toDer(), code);
    if (secret.isEmpty()) {
        emit pairingPrompt(tr("That code does not match. Type the code shown on the TV."));
        return;
    }
    sendPairing(outer(Secret, field(1, secret)));
}

void AndroidTv::connectTv() {
    m_wantRemote = true;
    openRemote();
}

void AndroidTv::openRemote() {
    if (m_remote.state() != QAbstractSocket::UnconnectedState)
        return;
    if (!QFile::exists(certificatePath()))
        return;
    m_remoteBuffer.clear();
    configure(m_remote);
    m_remote.connectToHostEncrypted(m_host, 6466);
}

void AndroidTv::sendRemote(const QByteArray &body) {
    if (m_remoteReady) {
        m_remote.write(varint(body.size()) + body);
        return;
    }
    if (m_queue.size() < 20)
        m_queue << body;
    m_wantRemote = true;
    openRemote();
}

void AndroidTv::onRemoteData() {
    m_remoteBuffer += m_remote.readAll();
    QByteArray message;
    while (takeMessage(&m_remoteBuffer, &message)) {
        for (const Field &f : parse(message)) {
            if (f.number == Configure) {
                const QByteArray device = field(1, QByteArray("Couch")) + field(2, QByteArray("Omarchy")) + field(3, 1)
                                        + field(4, QByteArray("1")) + field(5, QByteArray("couch"))
                                        + field(6, QByteArray("1.0.0"));
                m_remote.write([&] {
                    const QByteArray body = field(Configure, field(1, Features) + field(2, device));
                    return varint(body.size()) + body;
                }());
            } else if (f.number == SetActive) {
                const QByteArray body = field(SetActive, field(1, Features));
                m_remote.write(varint(body.size()) + body);
                if (!m_remoteReady) {
                    m_remoteReady = true;
                    emit connectedChanged();
                    for (const QByteArray &queued : std::exchange(m_queue, {}))
                        m_remote.write(varint(queued.size()) + queued);
                }
            } else if (f.number == PingRequest) {
                quint64 value = 0;
                for (const Field &inner : parse(f.bytes))
                    if (inner.number == 1)
                        value = inner.value;
                const QByteArray body = field(PingResponse, field(1, value));
                m_remote.write(varint(body.size()) + body);
            } else if (f.number == Start) {
                m_on = false;
                for (const Field &inner : parse(f.bytes))
                    if (inner.number == 1)
                        m_on = inner.value != 0;
            } else if (f.number == Error) {
                emit failed(tr("The TV reported an error."));
            }
        }
    }
}

void AndroidTv::key(int code) {
    sendRemote(field(KeyInject, field(1, quint64(code)) + field(2, Short)));
}

void AndroidTv::key(const QString &name) {
    static const QHash<QString, int> codes{{"up", 19},   {"down", 20}, {"left", 21}, {"right", 22},
                                           {"ok", 23},   {"back", 4},  {"home", 3},
                                           {"channelup", 166}, {"channeldown", 167},
                                           {"0", 7}, {"1", 8}, {"2", 9}, {"3", 10}, {"4", 11}, {"5", 12},
                                           {"6", 13}, {"7", 14}, {"8", 15}, {"9", 16}};
    if (codes.contains(name))
        key(codes.value(name));
}

// KEYCODE_POWER toggles, so it is only sent while the TV says it is on.
void AndroidTv::powerOff() {
    if (m_on)
        key(26);
}

// KEYCODE_WAKEUP does nothing to a TV already on. One fully off is
// reached by Wake-on-LAN, which TvControl sends.
void AndroidTv::powerOn() {
    key(224);
}

void AndroidTv::sendSource(const QByteArray &body, Completion done) {
    const QByteArray message = varint(body.size()) + body;
    if (m_remoteReady) {
        done(m_remote.write(message) == message.size());
        return;
    }
    auto *deadline = new QTimer(this);
    deadline->setSingleShot(true);
    connect(deadline, &QTimer::timeout, this, [deadline, done] {
        deadline->deleteLater();
        done(false);
    });
    connect(this, &AndroidTv::connectedChanged, deadline, [this, deadline, message, done] {
        if (m_remoteReady && deadline->isActive()) {
            deadline->stop();
            deadline->deleteLater();
            done(m_remote.write(message) == message.size());
        }
    });
    deadline->start(5000);
    connectTv();
}

void AndroidTv::switchInput(int hdmi, Completion done) {
    if (hdmi < 1 || hdmi > 4) {
        done(false);
        return;
    }
    // Android gives each HDMI source a distinct key code, starting at 243.
    sendSource(field(KeyInject, field(1, quint64(242 + hdmi)) + field(2, Short)), std::move(done));
}

QVariantList AndroidTv::knownApps() {
    // The protocol cannot list apps, so Couch offers the usual ones by
    // their app links, which open the app if it is installed.
    return {QVariantMap{{"id", "https://www.netflix.com/title"}, {"name", "Netflix"}},
            QVariantMap{{"id", "https://www.youtube.com"}, {"name", "YouTube"}},
            QVariantMap{{"id", "https://app.primevideo.com"}, {"name", "Prime Video"}},
            QVariantMap{{"id", "https://www.disneyplus.com"}, {"name", "Disney+"}},
            QVariantMap{{"id", "https://open.spotify.com"}, {"name", "Spotify"}},
            QVariantMap{{"id", "https://tv.apple.com"}, {"name", "Apple TV"}},
            QVariantMap{{"id", "market://launch?id=com.plexapp.android"}, {"name", "Plex"}},
            QVariantMap{{"id", "market://launch?id=org.xbmc.kodi"}, {"name", "Kodi"}},
            QVariantMap{{"id", "market://launch?id=tv.twitch.android.app"}, {"name", "Twitch"}},
            QVariantMap{{"id", "market://launch?id=com.google.android.youtube.tvmusic"}, {"name", "YouTube Music"}}};
}

void AndroidTv::requestApps() {
    emit appsReady(knownApps());
}

void AndroidTv::launchApp(const QString &id, Completion done) {
    if (id.isEmpty())
        done(false);
    else
        sendSource(field(AppLink, field(1, id.toUtf8())), std::move(done));
}

QByteArray AndroidTv::varint(quint64 value) {
    QByteArray out;
    do {
        quint8 byte = value & 0x7f;
        value >>= 7;
        if (value)
            byte |= 0x80;
        out.append(char(byte));
    } while (value);
    return out;
}

bool AndroidTv::readVarint(const QByteArray &data, int *at, quint64 *value) {
    *value = 0;
    for (int shift = 0; shift < 64 && *at < data.size(); shift += 7) {
        const quint8 byte = quint8(data.at((*at)++));
        *value |= quint64(byte & 0x7f) << shift;
        if (!(byte & 0x80))
            return true;
    }
    return false;
}

QByteArray AndroidTv::field(int number, quint64 value) {
    return varint(quint64(number) << 3) + varint(value);
}

QByteArray AndroidTv::field(int number, const QByteArray &bytes) {
    return varint((quint64(number) << 3) | 2) + varint(bytes.size()) + bytes;
}

QList<AndroidTv::Field> AndroidTv::parse(const QByteArray &message) {
    QList<Field> fields;
    int at = 0;
    while (at < message.size()) {
        quint64 key = 0, value = 0;
        if (!readVarint(message, &at, &key))
            break;
        const int number = int(key >> 3), type = int(key & 7);
        if (type == 0) {
            if (!readVarint(message, &at, &value))
                break;
            fields.append({number, value, {}, false});
        } else if (type == 2) {
            if (!readVarint(message, &at, &value) || value > quint64(message.size() - at))
                break;
            fields.append({number, 0, message.mid(at, int(value)), true});
            at += int(value);
        } else if (type == 5) {
            at += 4;
        } else if (type == 1) {
            at += 8;
        } else {
            break; // groups are not used by these messages
        }
    }
    return fields;
}

bool AndroidTv::takeMessage(QByteArray *buffer, QByteArray *message) {
    int at = 0;
    quint64 size = 0;
    if (!readVarint(*buffer, &at, &size) || size > 1024 * 1024 || quint64(buffer->size() - at) < size)
        return false;
    *message = buffer->mid(at, int(size));
    buffer->remove(0, at + int(size));
    return true;
}

bool AndroidTv::rsaNumbers(const QByteArray &der, QByteArray *modulus, QByteArray *exponent) {
    // Certificate ::= SEQUENCE { tbsCertificate SEQUENCE { [0] version?,
    // serial, signature, issuer, validity, subject, subjectPublicKeyInfo, ... } ... }
    int tag, start, end;
    if (!element(der, 0, &tag, &start, &end) || tag != 0x30)
        return false;
    const auto certificate = derChildren(der, start, end);
    if (certificate.isEmpty() || certificate.first().first != 0x30)
        return false;
    const auto tbs = derChildren(der, certificate.first().second.first, certificate.first().second.second);
    const int spkiIndex = !tbs.isEmpty() && tbs.first().first == 0xa0 ? 6 : 5;
    if (tbs.size() <= spkiIndex || tbs.at(spkiIndex).first != 0x30)
        return false;
    // SubjectPublicKeyInfo ::= SEQUENCE { algorithm, BIT STRING { RSAPublicKey } }
    const auto spki = derChildren(der, tbs.at(spkiIndex).second.first, tbs.at(spkiIndex).second.second);
    if (spki.size() < 2 || spki.at(1).first != 0x03)
        return false;
    const int bits = spki.at(1).second.first + 1; // past the unused-bits byte
    if (!element(der, bits, &tag, &start, &end) || tag != 0x30)
        return false;
    const auto numbers = derChildren(der, start, end);
    if (numbers.size() < 2 || numbers.at(0).first != 0x02 || numbers.at(1).first != 0x02)
        return false;
    *modulus = stripZeros(der.mid(numbers.at(0).second.first, numbers.at(0).second.second - numbers.at(0).second.first));
    *exponent = stripZeros(der.mid(numbers.at(1).second.first, numbers.at(1).second.second - numbers.at(1).second.first));
    return true;
}

QByteArray AndroidTv::pairingSecret(const QByteArray &clientCertificate, const QByteArray &serverCertificate,
                                    const QString &code) {
    const QByteArray digits = QByteArray::fromHex(code.trimmed().toLatin1());
    if (code.trimmed().size() != 6 || digits.size() != 3)
        return {};
    QByteArray clientModulus, clientExponent, serverModulus, serverExponent;
    if (!rsaNumbers(clientCertificate, &clientModulus, &clientExponent)
        || !rsaNumbers(serverCertificate, &serverModulus, &serverExponent))
        return {};
    QCryptographicHash hash(QCryptographicHash::Sha256);
    hash.addData(clientModulus);
    hash.addData(clientExponent);
    hash.addData(serverModulus);
    hash.addData(serverExponent);
    hash.addData(digits.mid(1));
    const QByteArray secret = hash.result();
    // The code's first byte repeats the hash's: a typo shows here.
    if (secret.at(0) != digits.at(0))
        return {};
    return secret;
}
