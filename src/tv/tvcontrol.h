#pragma once

#include <QHash>
#include <QJsonObject>
#include <QSet>
#include <QNetworkAccessManager>
#include <QObject>
#include <QPointer>
#include <QTimer>
#include <QUdpSocket>
#include <QVariantList>
#include <functional>

#include "cec.h"
#include "networktv.h"

// Controlling the TV, optional, over two channels behind one interface: an
// HDMI-CEC adapter (Cec) and the TV's own network remote (NetworkTv, one
// class per brand). Each action uses the channel that can do it, the other
// as a fallback:
//   turn the TV on with the PC      CEC, else network (Wake-on-LAN)
//   turn it off when the PC sleeps  CEC, else network
//   the TV's remote drives Couch    CEC only
//   open an app on the TV           network only
//   back to the PC's HDMI input     CEC, else network
//   TV volume                       network, else CEC
// With neither channel Couch works as before; with one, only what it can do
// shows. Settings and pairing credentials live in ~/.config/couch/tv.json,
// readable by the user alone.
class TvControl : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool cecInstalled READ cecInstalled CONSTANT)
    Q_PROPERTY(bool cecReady READ cecReady NOTIFY changed)
    Q_PROPERTY(bool configured READ configured NOTIFY changed)
    Q_PROPERTY(bool networkConnected READ networkConnected NOTIFY changed)
    Q_PROPERTY(QString brand READ brand NOTIFY changed)
    Q_PROPERTY(QString host READ host NOTIFY changed)
    Q_PROPERTY(QString tvName READ tvName NOTIFY changed)
    Q_PROPERTY(bool available READ available NOTIFY changed)
    Q_PROPERTY(bool canPowerOn READ canPowerOn NOTIFY changed)
    Q_PROPERTY(bool canPowerOff READ canPowerOff NOTIFY changed)
    Q_PROPERTY(bool canRemote READ canRemote NOTIFY changed)
    Q_PROPERTY(bool canApps READ canApps NOTIFY changed)
    Q_PROPERTY(bool canInput READ canInput NOTIFY changed)
    Q_PROPERTY(bool canVolume READ canVolume NOTIFY changed)
    Q_PROPERTY(bool powerWithPc READ powerWithPc WRITE setPowerWithPc NOTIFY changed)
    Q_PROPERTY(bool offOnSleep READ offOnSleep WRITE setOffOnSleep NOTIFY changed)
    Q_PROPERTY(bool remoteControlsCouch READ remoteControlsCouch WRITE setRemoteControlsCouch NOTIFY changed)
    Q_PROPERTY(int hdmiInput READ hdmiInput WRITE setHdmiInput NOTIFY changed)
    // Pairing with a network TV: what the user must do, a code to type (Android TV), the error if any.
    Q_PROPERTY(bool pairing READ pairing NOTIFY pairingChanged)
    Q_PROPERTY(QString pairingMessage READ pairingMessage NOTIFY pairingChanged)
    Q_PROPERTY(bool needsCode READ needsCode NOTIFY pairingChanged)
    Q_PROPERTY(QString pairingError READ pairingError NOTIFY pairingChanged)
    // TVs found on the home network: { brand, host, name }.
    Q_PROPERTY(QVariantList discovered READ discovered NOTIFY discoveredChanged)
    Q_PROPERTY(bool discovering READ discovering NOTIFY discoveredChanged)
    // The TV's apps: { id, name, icon }.
    Q_PROPERTY(QVariantList apps READ apps NOTIFY appsChanged)
    // The TV is showing one of its own apps, opened from Couch.
    Q_PROPERTY(bool tvAppShown READ tvAppShown NOTIFY tvAppShownChanged)

public:
    explicit TvControl(const QString &configPath = {}, QObject *parent = nullptr);

    bool cecInstalled() const { return Cec::installed() && Cec::allowed(); }
    void cecSetUp(); // after its setup ran
    bool cecReady() const { return m_cec.ready(); }
    bool configured() const { return m_tv; }
    bool networkConnected() const { return m_tv && m_tv->isConnected(); }
    QString brand() const { return m_config.value("brand").toString(); }
    QString host() const { return m_config.value("host").toString(); }
    QString tvName() const;
    bool available() const { return cecReady() || configured(); }
    bool canPowerOn() const { return cecReady() || (m_tv && (m_tv->supports(NetworkTv::PowerOn) || !mac().isEmpty())); }
    // Turns the TV off, when it goes off with the PC, and then runs `sleep`.
    // As soon as a sleep begins the network is taken down, too early for it.
    void offThen(std::function<void()> sleep);
    bool canPowerOff() const { return cecReady() || (m_tv && m_tv->supports(NetworkTv::PowerOff)); }
    bool canRemote() const { return cecReady(); }
    bool canApps() const { return m_tv && m_tv->supports(NetworkTv::LaunchApp); }
    bool canInput() const { return cecReady() || (m_tv && m_tv->supports(NetworkTv::SwitchInput)); }
    bool canVolume() const { return (m_tv && m_tv->supports(NetworkTv::Volume)) || cecReady(); }
    bool powerWithPc() const { return m_config.value("powerWithPc").toBool(true); }
    void setPowerWithPc(bool on) { set("powerWithPc", on); }
    bool offOnSleep() const { return m_config.value("offOnSleep").toBool(true); }
    void setOffOnSleep(bool on) { set("offOnSleep", on); }
    bool remoteControlsCouch() const { return m_config.value("remote").toBool(true); }
    void setRemoteControlsCouch(bool on) { set("remote", on); }
    int hdmiInput() const { return m_config.value("hdmi").toInt(1); }
    void setHdmiInput(int input) { set("hdmi", qBound(1, input, 4)); }
    bool pairing() const { return m_pairing; }
    QString pairingMessage() const { return m_pairingMessage; }
    bool needsCode() const { return m_pairing && m_tv && m_tv->needsCode(); }
    QString pairingError() const { return m_pairingError; }
    QVariantList discovered() const { return m_discovered; }
    bool discovering() const { return m_discoverTimer.isActive() || !m_probeQueue.isEmpty() || m_probing > 0; }
    QVariantList apps() const { return m_apps; }
    bool tvAppShown() const { return m_tvAppShown; }

    // Setting up a network TV: look for TVs, pick one (or type its
    // address), accept on the TV (or type its code), or forget it.
    Q_INVOKABLE void discover();
    Q_INVOKABLE void choose(const QString &brand, const QString &host);
    Q_INVOKABLE void submitCode(const QString &code);
    Q_INVOKABLE void cancelPairing();
    Q_INVOKABLE void forget();

    Q_INVOKABLE void powerOn();
    Q_INVOKABLE void powerOff();
    Q_INVOKABLE void volumeUp();
    Q_INVOKABLE void volumeDown();
    Q_INVOKABLE void mute();
    // A key for the TV itself while it shows one of its apps: "up", "down",
    // "left", "right", "ok", "back", "channelup", "channeldown", "0" to "9".
    Q_INVOKABLE void sendKey(const QString &name);
    // The name of a remote's or a keyboard's key (Qt::Key, and the keysym
    // behind it for those Qt has no name for), or nothing.
    static QString keyName(int key, quint32 keysym = 0);
    Q_INVOKABLE void refreshApps();
    Q_INVOKABLE void launchApp(const QString &id);
    // The TV back on the PC's input (after one of its apps).
    Q_INVOKABLE void returnToPc();

    // The machine is going to sleep (true) or woke up; Couch just started
    // with the session (login).
    void sleeping(bool before);
    // Couch is on the TV's screen: whatever HDMI input the TV shows now is
    // the PC's, so Couch learns it and goes back to that one later.
    void learnPcInput();
    // The HDMI number in a TV's own input name ("...hdmi@HDMI2/1" is 2), 0
    // when the name is not an HDMI input.
    static int hdmiFromSource(const QString &source);
    // The TV's HDMI input the PC is plugged into, as the TV itself tells the
    // PC over the cable (the CEC address in its EDID); 0 when it does not.
    static int hdmiFromEdid(const QByteArray &edid);
    // The same from every screen connected ({"DP-2", EDID}): the one Couch
    // is on when it can be the TV of this brand, else the only one that can.
    static int hdmiFromScreens(const QList<QPair<QString, QByteArray>> &screens, const QString &couchScreen,
                               const QString &brand);
    // How to know which screen Couch is on ("DP-2").
    void setScreen(std::function<QString()> screen) { m_screen = std::move(screen); }
    void sessionStarted();

    // Pure helpers, public for the tests.
    static QString brandFromSsdp(const QByteArray &response);
    // The other addresses of a local network, for looking for TVs directly:
    // a network larger than a /24 is looked at only around this machine.
    static QStringList lanHosts(const QString &address, int prefixLength);
    // What a TV's own web service says about it: {brand, label}, or empty
    // when the answer is not a TV's (Samsung on 8001, Roku on 8060).
    static QVariantMap identifyTv(int port, const QByteArray &reply);
    static QByteArray magicPacket(const QString &mac);
    static QString macFromArp(const QByteArray &arpTable, const QString &host);
    static QStringList brands() { return {"samsung", "lg", "androidtv", "roku"}; }

signals:
    void changed();
    void pairingChanged();
    void discoveredChanged();
    void appsChanged();
    void tvAppShownChanged();
    void sourceFinished(bool pc, bool success, const QString &message);
    void operationFailed(const QString &message);
    // A key on the TV's remote, when it drives Couch: "up", "down",
    // "left", "right", "ok", "back", "home", "play", "pause", "stop".
    void remoteKey(const QString &key);

private:
    NetworkTv *makeNetworkTv(const QString &brand, const QString &host);
    void useNetworkTv(NetworkTv *tv);
    void load();
    bool save(const QJsonObject &config);
    void setAppShown(bool shown);
    void detectPcInput();
    void wakeWithPc();
    quint64 m_inputOnceOn = 0; // the power-on that wants the PC's input
    bool m_offForSleep = false; // told before the sleep began
    void set(const QString &key, const QJsonValue &value);
    QString mac() const { return m_config.value("mac").toString(); }
    void wakeOnLan();
    void readDiscovery();
    void addDiscovered(const QString &brand, const QString &host, const QString &label = {});
    void probeNext();
    void portOpen(const QString &host, int port);

    QString m_configPath;
    std::function<QString()> m_screen;
    QJsonObject m_config;
    Cec m_cec;
    QPointer<NetworkTv> m_tv;
    bool m_pairing = false, m_tvAppShown = false, m_sourcePending = false;
    int m_wakeTries = 0;
    quint64 m_tvRevision = 0, m_sourceRevision = 0;
    QJsonObject m_previousConfig;
    QString m_pairingMessage, m_pairingError;
    QVariantList m_discovered, m_apps;
    QUdpSocket m_ssdp;
    QTimer m_discoverTimer;
    // The direct look: each address and port, a few at a time.
    QList<QPair<QString, int>> m_probeQueue;
    int m_probing = 0, m_probeRound = 0;
    QHash<QString, QSet<int>> m_openPorts;
    QNetworkAccessManager m_network;
};
