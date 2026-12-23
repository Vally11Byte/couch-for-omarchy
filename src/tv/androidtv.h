#pragma once

#include <QSslSocket>
#include <QTimer>

#include "networktv.h"
#include "websocket.h"

// Google TV and Android TV, through the protocol Google's own TV remote app
// uses ("Android TV Remote v2"): TLS on port 6467 to pair, with a code the
// TV shows, and on port 6466 for the remote itself. Both sides prove who
// they are with certificates; Couch makes its own once with `openssl`.
// Messages are protocol buffers, each preceded by its length as a varint;
// the few Couch needs are written by hand below.
class AndroidTv : public NetworkTv {
    Q_OBJECT

public:
    explicit AndroidTv(const QString &host, QObject *parent = nullptr, const QString &dataDirectory = {});

    QString brand() const override { return "androidtv"; }
    int actions() const override { return PowerOff | PowerOn | Volume | LaunchApp | ListApps | SwitchInput | Keys; }
    void setCredentials(const QJsonObject &credentials) override;
    void connectTv() override;
    void pair() override;
    bool needsCode() const override { return m_awaitingCode; }
    void submitCode(const QString &code) override;
    bool isConnected() const override { return m_remoteReady; }

    void powerOff() override;
    void drop() override { WebSocket::drop(m_remote); }
    void powerOn() override;
    void volumeUp() override { key(24); }
    void volumeDown() override { key(25); }
    void mute() override { key(164); }
    void launchApp(const QString &id, Completion done) override;
    void requestApps() override;
    void switchInput(int hdmi, Completion done) override;
    void key(const QString &name) override;

    // Pure helpers, public for the tests.
    static QByteArray varint(quint64 value);
    static bool readVarint(const QByteArray &data, int *at, quint64 *value);
    static QByteArray field(int number, quint64 value);             // varint field
    static QByteArray field(int number, const QByteArray &bytes);   // length-delimited field
    // The fields of one message: number -> raw value (varint as number, or bytes).
    struct Field { int number; quint64 value; QByteArray bytes; bool isBytes; };
    static QList<Field> parse(const QByteArray &message);
    // Takes one length-prefixed message off the front of `buffer`.
    static bool takeMessage(QByteArray *buffer, QByteArray *message);
    // The RSA modulus and exponent in a DER certificate, without leading zeros.
    static bool rsaNumbers(const QByteArray &certificateDer, QByteArray *modulus, QByteArray *exponent);
    // The pairing secret for `code` (six hex digits); empty when the code's
    // first byte does not match the hash, which means a typo.
    static QByteArray pairingSecret(const QByteArray &clientCertificate, const QByteArray &serverCertificate,
                                    const QString &code);
    static QVariantList knownApps();

private:
    void makeCertificate(std::function<void()> then);
    void configure(QSslSocket &socket);
    void sendPairing(const QByteArray &body);
    void onPairingData();
    void openRemote();
    void onRemoteData();
    void sendRemote(const QByteArray &body);
    void key(int code);
    QString certificatePath() const { return m_directory + "/cert.pem"; }
    QString keyPath() const { return m_directory + "/key.pem"; }

    QString m_directory;
    QSslSocket m_pairing, m_remote;
    QByteArray m_pairingBuffer, m_remoteBuffer;
    bool m_awaitingCode = false, m_remoteReady = false, m_on = true, m_wantRemote = false;
    QList<QByteArray> m_queue;
    void sendSource(const QByteArray &body, Completion done);
    void failPairing(const QString &message);
    bool m_pairingActive = false;
    QTimer m_retry, m_pairingDeadline;
};
