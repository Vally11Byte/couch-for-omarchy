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
    void episodes(const WatchItem &series, Episodes done) override;
    void search(const QString &words, By by, Episodes done) override;
    void genres(std::function<void(QStringList)> done) override;
    void play(const WatchItem &item) override;
    void check(std::function<void(QString)> done);
    // "Play", "Pause", or "Stop" for what the Kodi on this PC plays, which
    // has no media controls of the desktop's. False when it plays nothing.
    void media(const QString &method, std::function<void(bool)> done);
    static QString defaultAddress();
    static bool isPicture(QByteArray data);
    // What Kodi's own database holds, for while Kodi is closed.
    static Shelves localShelves(const QString &directory);
    static std::optional<Items> localEpisodes(const QString &directory, int series);
    static std::optional<Items> localSearch(const QString &directory, const QString &words, By by = Name);
    static QStringList localGenres(const QString &directory);
    std::function<void()> showLocalPlayer;

private:
    QNetworkRequest request(const QUrl &url) const;
    bool local() const;
    void resolveArtwork(Items items, const QUrl &endpoint, std::function<void(Items)> done);
    void rpc(const QString &method, const QJsonObject &params, WatchHttp::Response done);
    void withPlayer(std::function<void(int)> done);
    void start(const WatchItem &item, std::function<void(bool)> done);
    void open(const WatchItem &item, int retries, bool mayLaunch);
    void retriesAfterLaunch(const WatchItem &item, unsigned generation);
    QJsonObject m_config;
    QNetworkAccessManager m_network;
    QTemporaryDir m_artCache;
    unsigned m_generation = 0;
};
