#pragma once

#include "http.h"
#include "provider.h"

class Jellyfin : public WatchProvider {
    Q_OBJECT
public:
    using WatchProvider::WatchProvider;
    QString id() const override { return "jellyfin"; }
    QString name() const override { return tr("Jellyfin"); }
    void configure(const QJsonObject &config) override;
    bool configured() const override;
    void refresh(Completion done) override;
    void episodes(const WatchItem &series, Episodes done) override;
    void search(const QString &words, By by, Episodes done) override;
    void genres(std::function<void(QStringList)> done) override;
    void play(const WatchItem &item) override;
    std::function<QStringList()> mpvInput;
    static QByteArray authorization(const QString &token);
    void signIn(const QString &server, const QString &user, const QString &password,
                std::function<void(QJsonObject, QString)> done);

private:
    void get(const QString &path, const QString &query, WatchHttp::Response done);
    void start(const WatchItem &item, const QList<QJsonArray> &subtitles);
    QJsonObject m_config;
    QNetworkAccessManager m_network;
};
