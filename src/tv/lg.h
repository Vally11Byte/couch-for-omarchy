#pragma once

#include <QHash>
#include <QTimer>
#include <functional>

#include "networktv.h"
#include "websocket.h"

class LgTv : public NetworkTv {
    Q_OBJECT

public:
    explicit LgTv(const QString &host, QObject *parent = nullptr);
    ~LgTv() override;

    QString brand() const override { return "lg"; }
    int actions() const override { return PowerOff | Volume | LaunchApp | ListApps | SwitchInput | Keys; }
    void setCredentials(const QJsonObject &credentials) override;
    void connectTv() override;
    void pair() override;
    bool isConnected() const override { return m_authorized && m_socket.isOpen(); }

    void powerOff() override;
    void drop() override { m_socket.drop(); m_pointer.drop(); }
    void volumeUp() override;
    void volumeDown() override;
    void mute() override;
    void launchApp(const QString &id, Completion done) override;
    void requestApps() override;
    void switchInput(int hdmi, Completion done) override;
    void key(const QString &name) override;

    static QJsonObject registration(const QString &clientKey);
    static QString registrationKey(const QJsonObject &message);
    static QVariantList parseApps(const QJsonObject &payload);

private:
    using Response = std::function<void(const QJsonObject &)>;
    void open(bool secure);
    void connectionFailed(const QString &reason);
    void close();
    void onMessage(const QByteArray &text);
    void runWhenConnected(std::function<void()> command);
    void sourceRequest(const QString &uri, const QJsonObject &payload, Completion done);
    void request(const QString &uri, const QJsonObject &payload = {}, Response response = {});
    void sendButtons();
    void pointerFailed();

    WebSocket m_socket, m_pointer;
    QTimer m_idle, m_connectTimeout, m_pointerTimeout;
    QString m_clientKey;
    QList<std::function<void()>> m_commands;
    QHash<QString, Response> m_responses;
    QList<QByteArray> m_buttons;
    quint64 m_requestId = 0;
    bool m_authorized = false, m_pairing = false, m_secure = true, m_opening = false;
    bool m_pointerPending = false, m_mutePending = false, m_toggleMute = false;
};
