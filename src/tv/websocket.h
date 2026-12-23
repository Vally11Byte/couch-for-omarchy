#pragma once

#include <QByteArray>
#include <QObject>
#include <QSslSocket>
#include <QUrl>

// Just enough of a WebSocket client (RFC 6455) for talking to a smart TV on
// the home network, written on QtNetwork so Couch needs no extra Qt module:
// ws:// and wss:// (TVs use self-signed certificates, which are accepted),
// text frames out, text frames in, ping and close answered.
class WebSocket : public QObject {
    Q_OBJECT

public:
    explicit WebSocket(QObject *parent = nullptr);

    void open(const QUrl &url);
    void close();
    // Ends the connection and what it still had to send. An ordinary close
    // leaves that to Linux, which delivers it even after a sleep.
    void drop();
    static void drop(QAbstractSocket &socket);
    bool isOpen() const { return m_open; }
    bool sendText(const QByteArray &text);

    // Pure helpers, public for the tests.
    static QByteArray acceptKey(const QByteArray &key);
    // One frame from the client: always masked, as the RFC requires.
    static QByteArray frame(int opcode, const QByteArray &payload, const QByteArray &mask);
    // Takes one whole frame from the front of `buffer`; false when more
    // bytes are needed. `consumed` is how many bytes it used.
    static bool parseFrame(const QByteArray &buffer, int *opcode, bool *final, QByteArray *payload, int *consumed);

signals:
    void connected();
    void textReceived(const QByteArray &text);
    void disconnected();
    void failed(const QString &reason);

private:
    void onReadable();
    bool send(int opcode, const QByteArray &payload);
    void fail(const QString &reason);

    QSslSocket m_socket;
    QUrl m_url;
    QByteArray m_key, m_buffer, m_fragments;
    bool m_handshaken = false, m_open = false;
};
