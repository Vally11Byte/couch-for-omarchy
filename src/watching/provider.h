#pragma once

#include <QDateTime>
#include <QJsonObject>
#include <QObject>
#include <QStringList>
#include <QUrl>
#include <functional>
#include <optional>

struct WatchItem {
    enum Type { Film, Episode, Series };
    QString provider;
    QString id;
    Type type = Film;
    QString title;
    QString name; // an episode's own; title is its series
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
    int year = 0;
    QStringList genres;
    bool fromStart = false; // asked to play again from the beginning
};

// What the page of a film or series says besides its name.
struct WatchDetails {
    QString plot;
    double rating = 0; // out of ten
    QUrl backdrop;
    // How far it is now, when the server says: lists may be older.
    std::optional<double> position;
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
    // Every film, or every series. Their pictures may need artwork() before
    // they can be shown: a library is large, and few are seen at a time.
    virtual void library(bool series, Episodes done) = 0;
    virtual void artwork(const Items &items, std::function<void(Items)> done) { done(items); }
    virtual void details(const WatchItem &item, std::function<void(WatchDetails)> done) = 0;
    // A film or an episode, seen or not.
    virtual void setWatched(const WatchItem &item, bool watched, std::function<void(bool)> done) = 0;
    virtual void play(const WatchItem &item) = 0;

    Launch launch;
    Failure failure;
    std::function<void()> updated;
};
