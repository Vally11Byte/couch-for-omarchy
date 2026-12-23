#pragma once

#include <QDateTime>
#include <QJsonObject>
#include <QObject>
#include <QUrl>
#include <functional>
#include <optional>

struct WatchItem {
    enum Type { Film, Episode, Series };
    QString provider;
    QString id;
    Type type = Film;
    QString title;
    QString subtitle;
    QString episode; // "S2 E5", empty for a film
    double position = 0;
    double duration = 0;
    QUrl art;
    QDateTime lastPlayed;
    QDateTime added;
    QString series; // the id of an episode's series
    int season = -1;
    int number = -1;
    bool watched = false;
};

class WatchProvider : public QObject {
public:
    using Items = QList<WatchItem>;
    // What the home shows of a server. A list that did not come is empty of
    // value rather than of items, and the home keeps the one it had.
    struct Shelves {
        std::optional<Items> watching, films, series;
    };
    using Completion = std::function<void(Shelves)>;
    using Episodes = std::function<void(std::optional<Items>)>;
    using Launch = std::function<void(const QString &, const QStringList &)>;
    using Failure = std::function<void(const QString &)>;

    using QObject::QObject;
    virtual QString id() const = 0;
    virtual QString name() const = 0;
    virtual void configure(const QJsonObject &config) = 0;
    virtual bool configured() const = 0;
    virtual void refresh(Completion done) = 0;
    virtual void episodes(const WatchItem &series, Episodes done) = 0;
    // Films and series with these words in their names, or of this genre,
    // from the whole library.
    enum By { Name, Genre };
    virtual void search(const QString &words, By by, Episodes done) = 0;
    virtual void genres(std::function<void(QStringList)> done) = 0;
    virtual void play(const WatchItem &item) = 0;

    Launch launch;
    Failure failure;
    std::function<void()> updated;
};
