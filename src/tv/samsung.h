#pragma once

#include <QElapsedTimer>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QSet>
#include <QTimer>

#include "networktv.h"
#include "websocket.h"

// Samsung Tizen TVs (2016 on): the remote-control WebSocket on port 8002
// (TLS), and the REST info on port 8001. The first connection makes the TV
// ask "Allow Couch?"; accepting gives a token that later connections send.
//
// The apps: older TVs list them on the remote-control channel
// (ed.installedApp.get). Newer ones (seen on a 2024 Q60D) never answer that;
// they list the apps of their home screen on the quick-settings channel the
// SmartThings app uses (com.samsung.tv.mobilebff, get.apptiles, no pairing
// needed), and answer for one installed app at a time over REST. Couch asks
// all three and offers what comes back.
class SamsungTv : public NetworkTv {
    Q_OBJECT

public:
    explicit SamsungTv(const QString &host, QObject *parent = nullptr);
    ~SamsungTv() override;

    QString brand() const override { return "samsung"; }
    int actions() const override { return PowerOff | PowerOn | Volume | LaunchApp | ListApps | SwitchInput | Keys; }
    void setCredentials(const QJsonObject &credentials) override;
    void connectTv() override;
    void pair() override;
    bool isConnected() const override { return m_socket.isOpen() && m_authorized; }

    void powerOff() override;
    void drop() override;
    void powerOn() override;
    void volumeUp() override { sendKey("KEY_VOLUP"); }
    void volumeDown() override { sendKey("KEY_VOLDOWN"); }
    void mute() override { sendKey("KEY_MUTE"); }
    void launchApp(const QString &id, Completion done) override;
    void requestApps() override;
    void switchInput(int hdmi, Completion done) override;
    void setPcSource(const QString &source) override { m_pcSource = source; }
    void readCurrentSource() override;
    void key(const QString &name) override;

    // Pure, for the tests.
    static QByteArray keyMessage(const QString &key);
    static QString remoteKeyName(const QString &name);
    static QVariantList parseApps(const QJsonObject &event);
    static QString channelPath(const QString &token);
    // Well-known Tizen app ids, asked one by one for installed apps that are
    // not on the home screen; and an answer of /api/v2/applications/<id>.
    static QStringList knownAppIds();
    static QVariantMap appFromRest(const QByteArray &reply);
    // A request on the quick-settings channel, and the apps in its answer
    // to get.apptiles (a web app by its Tizen id, anything else by its tile
    // id, such as "s/livetv@TVPLUS"; inputs are left out).
    static QByteArray tilesRequest(const QString &request, const QJsonObject &params);
    static QVariantList parseTiles(const QByteArray &message);
    // The input on screen in an answer to get.extsources, or empty.
    static QString currentSourceFrom(const QByteArray &message);

private:
    void open();
    void send(const QByteArray &message, Completion done = {});
    void sendKey(const QString &key);
    void onMessage(const QByteArray &text);
    void onTilesMessage(const QByteArray &text);
    void sendTiles(const QByteArray &message, Completion done = {});
    using Queue = QList<std::function<void(bool)>>;
    void queueCommand(WebSocket &socket, Queue &queue, bool ready, const QByteArray &message, Completion done);
    void addApps(const QVariantList &apps);
    // The TV's power state from its REST info: "on", "standby", or empty
    // when it does not answer (off, or an older model).
    void shut(quint64 revision, QElapsedTimer since);
    void wake(quint64 revision, QElapsedTimer since);
    bool m_silent = false; // did not answer the last time it was asked
    quint64 m_powerRevision = 0; // a newer power command ends the last one
    void readInfo(std::function<void(const QString &power)> done);

    WebSocket m_socket;
    QNetworkAccessManager m_network;
    QString m_token;
    bool m_authorized = false, m_pairing = false;
    Queue m_queue;     // sent once the TV has accepted Couch
    QHash<QString, int> m_appTypes; // app id -> Samsung's app_type
    WebSocket m_tiles;              // the quick-settings channel, opened when needed
    bool m_tilesReady = false;
    Queue m_tilesQueue; // sent once that channel is ready
    QTimer m_tilesIdle;
    QVariantList m_found;           // the apps found so far, from any source
    QString m_pcSource;             // the PC's input as the TV names it
    QTimer m_idle;                  // the socket closes when unused
};
