#pragma once

#include <QNetworkAccessManager>
#include <QUrl>

#include "networktv.h"

class RokuTv : public NetworkTv {
    Q_OBJECT

public:
    explicit RokuTv(const QString &host, QObject *parent = nullptr);

    QString brand() const override { return "roku"; }
    int actions() const override { return PowerOff | PowerOn | Volume | LaunchApp | ListApps | SwitchInput | Keys; }
    void connectTv() override;
    void pair() override;
    bool isConnected() const override { return m_connected; }

    void powerOff() override;
    void powerOn() override;
    void volumeUp() override;
    void volumeDown() override;
    void mute() override;
    void launchApp(const QString &id, Completion done) override;
    void requestApps() override;
    void switchInput(int hdmi, Completion done) override;
    void key(const QString &name) override;

    static QVariantList parseApps(const QByteArray &xml, const QUrl &baseUrl);
    static QString deviceMac(const QByteArray &xml);

private:
    enum class Request { DeviceInfo, Apps, Command };

    void send(Request kind, const QString &path, Completion done = {});
    void press(const QString &button);

    QNetworkAccessManager m_network;
    QUrl m_baseUrl;
    bool m_connected = false, m_pairing = false, m_probing = false;
};
