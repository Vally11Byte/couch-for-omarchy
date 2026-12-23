#pragma once

#include <QJsonObject>
#include <QObject>
#include <QString>
#include <QVariantList>
#include <functional>

// A smart TV driven over the home network. Each brand (Samsung Tizen, LG
// webOS, Google/Android TV, Roku) is one subclass; TvControl only talks to
// this interface, so adding a brand is one new class and one line in
// TvControl::makeNetworkTv.
//
// Life cycle: TvControl creates the backend with the TV's address, gives it
// the credentials saved from an earlier pairing (setCredentials), and calls
// connectTv(). Without credentials it calls pair() instead: the backend asks
// the TV, which shows a prompt (or a code, for Android TV: needsCode() and
// submitCode()), and emits paired() with what to save. Every command is
// fire and forget; failures come back through failed().
class NetworkTv : public QObject {
    Q_OBJECT

public:
    enum Action {
        PowerOff = 1,
        PowerOn = 2,      // over the network itself; Wake-on-LAN is TvControl's
        Volume = 4,       // up, down, mute
        LaunchApp = 8,
        ListApps = 16,    // the TV can say which apps it has
        SwitchInput = 32, // to an HDMI input by number
        Keys = 64         // arrows, OK, back, home: a remote over the network
    };

    explicit NetworkTv(const QString &host, QObject *parent = nullptr) : QObject(parent), m_host(host) {}

    virtual QString brand() const = 0;  // "samsung", "lg", "androidtv", "roku"
    virtual int actions() const = 0;    // Action flags
    bool supports(Action action) const { return actions() & action; }
    QString host() const { return m_host; }

    virtual void setCredentials(const QJsonObject &credentials) { Q_UNUSED(credentials) }
    virtual void connectTv() = 0;
    virtual void pair() = 0;
    virtual bool needsCode() const { return false; }
    virtual void submitCode(const QString &code) { Q_UNUSED(code) }
    virtual bool isConnected() const = 0;

    virtual void powerOff() {}
    // Forgets the connection and every command still in it.
    virtual void drop() {}
    virtual void powerOn() {}
    virtual void volumeUp() {}
    virtual void volumeDown() {}
    virtual void mute() {}
    // `id` comes from appsReady(), or from the brand's well-known list.
    struct SourceResult {
        SourceResult(bool success, const QString &message = {}) : ok(success), reason(message) {}
        bool ok;
        QString reason;
    };
    using Completion = std::function<void(SourceResult)>;
    virtual void launchApp(const QString &, Completion done) { done(false); }
    virtual void requestApps() {}
    // 1-4: the HDMI input the PC is plugged into.
    virtual void switchInput(int, Completion done) { done(false); }
    // The PC's input as the TV itself names it, once learned: a TV that can
    // switch to a named input uses it in place of the number.
    virtual void setPcSource(const QString &source) { Q_UNUSED(source) }
    // Asks which input the TV shows now; the answer is currentSource().
    virtual void readCurrentSource() {}
    // "up", "down", "left", "right", "ok", "back", "home", "channelup",
    // "channeldown", "0" to "9"; one the TV does not have does nothing
    virtual void key(const QString &name) { Q_UNUSED(name) }

signals:
    void connectedChanged();
    // After powerOff(), from a TV that can tell: it was told, or was off.
    void poweredOff();
    // After powerOn(), from a TV that can tell: it is on.
    void poweredOn();
    // While powerOn() waits: the TV does not answer, Wake-on-LAN may help.
    void unreachable();
    // Pairing: what the TV wants the user to do ("Accept Couch on the TV").
    void pairingPrompt(const QString &message);
    void paired(const QJsonObject &credentials);
    void pairingFailed(const QString &reason);
    // { id, name, icon (URL or empty) } for each app the TV has.
    void appsReady(const QVariantList &apps);
    // The TV's MAC address, learned along the way, for Wake-on-LAN.
    void macLearned(const QString &mac);
    // The input on screen, as the TV names it ("s/source.layer.hdmi@HDMI2").
    void currentSource(const QString &source);
    void failed(const QString &reason);

protected:
    QString m_host;
};
