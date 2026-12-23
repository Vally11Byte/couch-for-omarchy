#include "websocket.h"

#include <QCryptographicHash>
#include <QRandomGenerator>
#include <sys/socket.h>

WebSocket::WebSocket(QObject *parent) : QObject(parent) {
    auto handshake = [this] {
        QByteArray nonce(16, Qt::Uninitialized);
        for (char &c : nonce)
            c = char(QRandomGenerator::global()->bounded(256));
        m_key = nonce.toBase64();
        QByteArray path = m_url.path(QUrl::FullyEncoded).toUtf8();
        if (path.isEmpty())
            path = "/";
        if (m_url.hasQuery())
            path += "?" + m_url.query(QUrl::FullyEncoded).toUtf8();
        const QByteArray host = m_url.host().toUtf8() + ":" + QByteArray::number(m_url.port());
        m_socket.write("GET " + path + " HTTP/1.1\r\n"
                       "Host: " + host + "\r\n"
                       "Upgrade: websocket\r\n"
                       "Connection: Upgrade\r\n"
                       "Sec-WebSocket-Key: " + m_key + "\r\n"
                       "Sec-WebSocket-Version: 13\r\n\r\n");
    };
    // Plain ws:// starts at `connected`; wss:// once TLS is up.
    connect(&m_socket, &QSslSocket::connected, this, [this, handshake] {
        if (m_url.scheme() == "ws")
            handshake();
    });
    connect(&m_socket, &QSslSocket::encrypted, this, handshake);
    // A TV's certificate is its own, signed by nobody; on the home network
    // that is the norm, so it is accepted rather than refused.
    connect(&m_socket, &QSslSocket::sslErrors, this, [this] { m_socket.ignoreSslErrors(); });
    connect(&m_socket, &QSslSocket::readyRead, this, &WebSocket::onReadable);
    connect(&m_socket, &QSslSocket::disconnected, this, [this] {
        const bool was = m_open;
        m_open = m_handshaken = false;
        if (was)
            emit disconnected();
    });
    connect(&m_socket, &QSslSocket::errorOccurred, this, [this](QAbstractSocket::SocketError) {
        if (!m_open)
            fail(m_socket.errorString());
    });
}

void WebSocket::open(const QUrl &url) {
    close();
    m_url = url;
    m_buffer.clear();
    m_fragments.clear();
    const bool secure = url.scheme() == "wss";
    if (m_url.port() < 0)
        m_url.setPort(secure ? 443 : 80);
    if (secure) {
        m_socket.setPeerVerifyMode(QSslSocket::VerifyNone);
        m_socket.connectToHostEncrypted(m_url.host(), quint16(m_url.port()));
    } else {
        m_socket.connectToHost(m_url.host(), quint16(m_url.port()));
    }
}

void WebSocket::close() {
    if (m_open)
        send(0x8, QByteArray());
    m_open = m_handshaken = false;
    m_socket.abort();
}

void WebSocket::drop() {
    m_open = m_handshaken = false;
    drop(m_socket);
}

void WebSocket::drop(QAbstractSocket &socket) {
    if (socket.socketDescriptor() >= 0) {
        const linger now{1, 0};
        setsockopt(int(socket.socketDescriptor()), SOL_SOCKET, SO_LINGER, &now, sizeof now);
    }
    socket.abort();
}

bool WebSocket::sendText(const QByteArray &text) {
    return m_open && send(0x1, text);
}

bool WebSocket::send(int opcode, const QByteArray &payload) {
    QByteArray mask(4, Qt::Uninitialized);
    for (char &c : mask)
        c = char(QRandomGenerator::global()->bounded(256));
    const auto bytes = frame(opcode, payload, mask);
    return m_socket.write(bytes) == bytes.size();
}

void WebSocket::fail(const QString &reason) {
    m_open = m_handshaken = false;
    m_socket.abort();
    emit failed(reason);
}

QByteArray WebSocket::acceptKey(const QByteArray &key) {
    return QCryptographicHash::hash(key + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11", QCryptographicHash::Sha1).toBase64();
}

QByteArray WebSocket::frame(int opcode, const QByteArray &payload, const QByteArray &mask) {
    QByteArray out;
    out.append(char(0x80 | (opcode & 0x0f)));
    const qint64 size = payload.size();
    if (size < 126) {
        out.append(char(0x80 | size));
    } else if (size < 65536) {
        out.append(char(0x80 | 126));
        out.append(char((size >> 8) & 0xff));
        out.append(char(size & 0xff));
    } else {
        out.append(char(0x80 | 127));
        for (int shift = 56; shift >= 0; shift -= 8)
            out.append(char((size >> shift) & 0xff));
    }
    out.append(mask);
    for (qint64 i = 0; i < size; ++i)
        out.append(char(payload.at(i) ^ mask.at(i % 4)));
    return out;
}

bool WebSocket::parseFrame(const QByteArray &buffer, int *opcode, bool *final, QByteArray *payload, int *consumed) {
    if (buffer.size() < 2)
        return false;
    const auto byte = [&](int i) { return quint8(buffer.at(i)); };
    *final = byte(0) & 0x80;
    *opcode = byte(0) & 0x0f;
    const bool masked = byte(1) & 0x80;
    qint64 size = byte(1) & 0x7f;
    int at = 2;
    if (size == 126) {
        if (buffer.size() < 4)
            return false;
        size = (qint64(byte(2)) << 8) | byte(3);
        at = 4;
    } else if (size == 127) {
        if (buffer.size() < 10)
            return false;
        size = 0;
        for (int i = 2; i < 10; ++i)
            size = (size << 8) | byte(i);
        at = 10;
    }
    QByteArray mask;
    if (masked) {
        if (buffer.size() < at + 4)
            return false;
        mask = buffer.mid(at, 4);
        at += 4;
    }
    if (size > 16 * 1024 * 1024 || buffer.size() < at + size)
        return false;
    *payload = buffer.mid(at, size);
    if (masked)
        for (qint64 i = 0; i < size; ++i)
            (*payload)[i] = char(payload->at(i) ^ mask.at(i % 4));
    *consumed = at + int(size);
    return true;
}

void WebSocket::onReadable() {
    m_buffer += m_socket.readAll();
    if (!m_handshaken) {
        const int end = m_buffer.indexOf("\r\n\r\n");
        if (end < 0) {
            if (m_buffer.size() > 65536)
                fail("handshake too long");
            return;
        }
        const QByteArray head = m_buffer.left(end);
        m_buffer.remove(0, end + 4);
        const QList<QByteArray> lines = head.split('\n');
        if (lines.isEmpty() || !lines.first().contains(" 101")) {
            fail(QString::fromUtf8(lines.value(0).trimmed()));
            return;
        }
        bool accepted = false;
        for (const QByteArray &line : lines) {
            const int colon = line.indexOf(':');
            if (colon > 0 && line.left(colon).trimmed().toLower() == "sec-websocket-accept")
                accepted = line.mid(colon + 1).trimmed() == acceptKey(m_key);
        }
        if (!accepted) {
            fail("bad handshake");
            return;
        }
        m_handshaken = m_open = true;
        emit connected();
    }
    int opcode = 0, consumed = 0;
    bool final = false;
    QByteArray payload;
    while (m_open && parseFrame(m_buffer, &opcode, &final, &payload, &consumed)) {
        m_buffer.remove(0, consumed);
        switch (opcode) {
        case 0x0: // continuation
        case 0x1: // text
        case 0x2: // binary, treated like text by the TVs that send it
            m_fragments += payload;
            if (final) {
                const QByteArray message = m_fragments;
                m_fragments.clear();
                emit textReceived(message);
            }
            break;
        case 0x8:
            send(0x8, QByteArray());
            m_socket.disconnectFromHost();
            break;
        case 0x9:
            send(0xA, payload);
            break;
        default:
            break;
        }
    }
}
