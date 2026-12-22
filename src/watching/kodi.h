#pragma once

#include "http.h"
#include "provider.h"

#include <QTemporaryDir>

class Kodi : public WatchProvider {
    Q_OBJECT
public:
    using WatchProvider::WatchProvider;
    QString id() const override { return "kodi"; }
    QString name() const override { return tr("Kodi"); }
    void configure(const QJsonObject &config) override;
    bool configured() const override;
    void refresh(Completion done) override;
    void play(const WatchItem &item) override;
    void check(std::function<void(QString)> done);
    static QString defaultAddress();
    std::function<void()> showLocalPlayer;

private:
    QNetworkRequest request(const QUrl &url) const;
    void resolveArtwork(Items items, const QUrl &endpoint, Completion done);
    void rpc(const QString &method, const QJsonObject &params, WatchHttp::Response done);
    void open(const WatchItem &item, int retries, bool mayLaunch);
    void retriesAfterLaunch(const WatchItem &item, unsigned generation);
    QJsonObject m_config;
    QNetworkAccessManager m_network;
    QTemporaryDir m_artCache;
    unsigned m_generation = 0;
};
