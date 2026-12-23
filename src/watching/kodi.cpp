#include "kodi.h"
#include "items.h"
#include "../tiles.h"

#include <QBuffer>
#include <QCryptographicHash>
#include <QDir>
#include <QSaveFile>
#include <memory>
#include <QFile>
#include <QStandardPaths>
#include <QFutureWatcher>
#include <QImageReader>
#include <QJsonArray>
#include <QRegularExpression>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QTimer>
#include <QUuid>
#include <QtConcurrentRun>

namespace {

// How many series under way get their next episode looked up.
constexpr int nextLimit = 8;

QJsonArray episodeProperties() {
    return {"resume", "showtitle", "season", "episode", "art", "lastplayed", "playcount", "runtime", "tvshowid"};
}

QJsonArray filmProperties() { return {"resume", "art", "lastplayed", "playcount", "dateadded", "runtime"}; }
QJsonArray seriesProperties() { return {"art", "playcount", "lastplayed", "dateadded"}; }

QString databaseFolder() { return QDir::homePath() + "/.kodi/userdata/Database"; }

// Opens the newest of Kodi's video databases, only to read it.
bool readLibrary(const QDir &directory, const std::function<bool(QSqlDatabase &)> &read) {
    static const QRegularExpression version("^MyVideos(\\d+)\\.db$");
    int newest = -1;
    QString path;
    for (const auto &name : directory.entryList({"MyVideos*.db"}, QDir::Files | QDir::Readable)) {
        const auto match = version.match(name);
        if (match.hasMatch() && match.captured(1).toInt() > newest) {
            newest = match.captured(1).toInt();
            path = directory.filePath(name);
        }
    }
    if (path.isEmpty() || !QSqlDatabase::isDriverAvailable("QSQLITE"))
        return false;

    const auto connection = QUuid::createUuid().toString();
    bool complete;
    {
        auto database = QSqlDatabase::addDatabase("QSQLITE", connection);
        database.setConnectOptions("QSQLITE_OPEN_READONLY;QSQLITE_BUSY_TIMEOUT=1000");
        database.setDatabaseName(path);
        complete = database.open() && read(database);
    }
    QSqlDatabase::removeDatabase(connection);
    return complete;
}

QString artOf(const QString &id, const QString &type, const QString &first, const QString &second) {
    return " (SELECT url FROM art WHERE media_id=" + id + " AND media_type='" + type + "' ORDER BY CASE type WHEN '" + first
        + "' THEN 0 WHEN '" + second + "' THEN 1 ELSE 2 END LIMIT 1)";
}

// Films or episodes, in the shape Kodi's web server gives them.
std::optional<QJsonObject> readVideos(QSqlDatabase &database, bool episodes, bool upright, const QString &rest) {
    const QString type = episodes ? "episode" : "movie";
    const QString id = episodes ? "media.idEpisode" : "media.idMovie";
    QSqlQuery query(database);
    // Resume bookmarks are per file. Kodi's other bookmarks include
    // chapters and manually saved positions.
    if (!query.exec("SELECT " + id + ", media.c00, f.lastPlayed, b.timeInSeconds, b.totalTimeInSeconds,"
                    + artOf(id, type, upright ? "poster" : "thumb", upright ? "thumb" : "poster")
                    + ", f.playCount, f.dateAdded" + (episodes ? ", show.c00, media.c12, media.c13, media.idShow" : ", '', -1, -1, -1")
                    + " FROM " + type + " media JOIN files f ON f.idFile=media.idFile"
                      " LEFT JOIN bookmark b ON b.idFile=f.idFile AND b.type=1"
                    + (episodes ? " LEFT JOIN tvshow show ON show.idShow=media.idShow" : "") + " " + rest))
        return {};
    QJsonArray entries;
    while (query.next()) {
        QJsonObject entry{{episodes ? "episodeid" : "movieid", query.value(0).toInt()},
                          {"label", query.value(1).toString()}, {"lastplayed", query.value(2).toString()},
                          {"resume", QJsonObject{{"position", query.value(3).toDouble()}, {"total", query.value(4).toDouble()}}},
                          {"art", QJsonObject{{upright ? "poster" : "thumb", query.value(5).toString()}}},
                          {"playcount", query.value(6).toInt()}, {"dateadded", query.value(7).toString()}};
        if (episodes) {
            entry.insert("showtitle", query.value(8).toString());
            entry.insert("season", query.value(9).toInt());
            entry.insert("episode", query.value(10).toInt());
            entry.insert("tvshowid", query.value(11).toInt());
        }
        entries.append(entry);
    }
    return QJsonObject{{"result", QJsonObject{{episodes ? "episodes" : "movies", entries}}}};
}

struct Show {
    int id, total, seen;
    QString title, added, lastPlayed, art;
};

// A series is as new, and as recently seen, as the last of its episodes.
bool readShows(QSqlDatabase &database, const QString &where, QList<Show> &shows) {
    QSqlQuery query(database);
    if (!query.exec("SELECT show.idShow, show.c00, MAX(f.dateAdded) added, MAX(f.lastPlayed), COUNT(*), COUNT(NULLIF(f.playCount,0)),"
                    + artOf("show.idShow", "tvshow", "poster", "thumb")
                    + " FROM tvshow show JOIN episode media ON media.idShow=show.idShow JOIN files f ON f.idFile=media.idFile "
                    + where + " GROUP BY show.idShow ORDER BY added DESC"))
        return false;
    while (query.next())
        shows.append({query.value(0).toInt(), query.value(4).toInt(), query.value(5).toInt(), query.value(1).toString(),
                      query.value(2).toString(), query.value(3).toString(), query.value(6).toString()});
    return true;
}

WatchProvider::Items seriesOf(const QList<Show> &shows) {
    QJsonArray entries;
    for (const auto &show : shows)
        entries.append(QJsonObject{{"tvshowid", show.id}, {"label", show.title}, {"dateadded", show.added}, {"lastplayed", show.lastPlayed},
                                   {"playcount", int(show.seen == show.total)}, {"art", QJsonObject{{"poster", show.art}}}});
    return WatchItems::kodiSeries({{"result", QJsonObject{{"tvshows", entries}}}});
}

std::optional<WatchProvider::Items> readEpisodes(QSqlDatabase &database, int series) {
    const auto found = readVideos(database, true, false, "WHERE media.idShow=" + QString::number(series));
    if (!found)
        return {};
    return WatchItems::kodi(*found, true, {}, WatchItems::All);
}

bool runningKodi() {
    // Only launch Kodi when there is no existing local instance. An
    // instance with its web server disabled needs a settings change.
    const QDir processes("/proc");
    for (const auto &pid : processes.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        bool numeric = false;
        pid.toInt(&numeric);
        if (!numeric)
            continue;
        QFile comm(processes.filePath(pid + "/comm"));
        if (comm.open(QIODevice::ReadOnly)) {
            const auto name = comm.readLine().trimmed();
            if (name == "kodi.bin" || name == "kodi")
                return true;
        }
    }
    return false;
}

}

QString Kodi::defaultAddress() { return "http://localhost:8080/jsonrpc"; }

void Kodi::configure(const QJsonObject &config) {
    if (config != m_config)
        ++m_generation;
    m_config = config;
}

bool Kodi::configured() const {
    return m_config.value("enabled").toBool(!m_config.isEmpty())
        && Tiles::validUrl(m_config.value("url").toString(defaultAddress()));
}

QNetworkRequest Kodi::request(const QUrl &url) const {
    QNetworkRequest request(url);
    const auto user = m_config.value("username").toString();
    const auto password = m_config.value("password").toString();
    if (!user.isEmpty() || !password.isEmpty())
        request.setRawHeader("Authorization", "Basic " + (user + ":" + password).toUtf8().toBase64());
    request.setTransferTimeout(5000);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::SameOriginRedirectPolicy);
    return request;
}

void Kodi::rpc(const QString &method, const QJsonObject &params, WatchHttp::Response done) {
    const QUrl url(m_config.value("url").toString(defaultAddress()));
    WatchHttp::request(m_network, request(url), {{"jsonrpc", "2.0"}, {"id", 1}, {"method", method}, {"params", params}},
                       std::move(done));
}

// Kodi often sends a picture without saying it is one, so the data tells.
bool Kodi::isPicture(QByteArray data) {
    QBuffer buffer(&data);
    return buffer.open(QIODevice::ReadOnly) && !QImageReader::imageFormat(&buffer).isEmpty();
}

void Kodi::resolveArtwork(Items items, const QUrl &endpoint, std::function<void(Items)> done) {
    if (m_config.value("username").toString().isEmpty() || !m_artCache.isValid())
        return done(std::move(items));

    struct Batch {
        Items items;
        int pending = 0;
    };
    auto batch = std::make_shared<Batch>();
    batch->items = std::move(items);
    for (auto &item : batch->items) {
        const QUrl url = item.art;
        // Never send Kodi credentials to a third-party artwork server.
        if (url.scheme() != endpoint.scheme() || url.host() != endpoint.host() ||
            url.port() != endpoint.port() || !url.path().startsWith("/image/"))
            continue;
        const QString hash = QString::fromLatin1(QCryptographicHash::hash(url.toEncoded(), QCryptographicHash::Sha256).toHex());
        const QString path = m_artCache.filePath(hash);
        if (QFileInfo::exists(path)) {
            item.art = QUrl::fromLocalFile(path);
            continue;
        }
        ++batch->pending;
        auto *reply = m_network.get(request(url));
        connect(reply, &QNetworkReply::finished, this, [batch, entry = &item, done, reply, path] {
            entry->art = QUrl();
            const auto image = reply->readAll();
            if (reply->error() == QNetworkReply::NoError && isPicture(image)) {
                QSaveFile file(path);
                if (file.open(QIODevice::WriteOnly) && file.write(image) == image.size() && file.commit())
                    entry->art = QUrl::fromLocalFile(path);
            }
            reply->deleteLater();
            if (!--batch->pending)
                done(std::move(batch->items));
        });
    }
    if (!batch->pending)
        done(std::move(batch->items));
}

void Kodi::check(std::function<void(QString)> done) {
    rpc("JSONRPC.Ping", {}, [done = std::move(done)](int status, const QJsonObject &reply) {
        if (reply.value("result") == "pong")
            done({});
        else if (status == 401 || status == 403)
            done(tr("Kodi rejected the username or password"));
        else
            done(tr("Could not reach Kodi. Enable its web server and check the address."));
    });
}

WatchProvider::Shelves Kodi::localShelves(const QString &directory) {
    Shelves shelves;
    const bool complete = readLibrary(directory, [&shelves](QSqlDatabase &database) {
        const QString halfway = "WHERE b.timeInSeconds>0 ORDER BY f.lastPlayed DESC LIMIT 30";
        const auto films = readVideos(database, false, false, halfway);
        const auto episodes = readVideos(database, true, false, halfway);
        const auto newest = readVideos(database, false, true, "ORDER BY f.dateAdded DESC LIMIT 20");
        QList<Show> shows;
        if (!films || !episodes || !newest || !readShows(database, {}, shows))
            return false;
        QList<QPair<QString, int>> begun;
        for (const auto &show : shows)
            if (show.seen > 0 && show.seen < show.total)
                begun.append({show.lastPlayed, show.id});
        std::sort(begun.begin(), begun.end(), std::greater<>());
        Items next;
        for (const auto &[seen, id] : begun.mid(0, nextLimit)) {
            const auto all = readEpisodes(database, id);
            if (!all)
                return false;
            if (auto one = WatchItems::nextEpisode(*all)) {
                one->lastPlayed = QDateTime::fromString(seen, "yyyy-MM-dd HH:mm:ss");
                next << *one;
            }
        }
        shelves.watching = WatchItems::withNext(WatchItems::kodi(*episodes, true) + WatchItems::kodi(*films, false), next);
        shelves.films = WatchItems::kodi(*newest, false, {}, WatchItems::All);
        shelves.series = seriesOf(shows.mid(0, 20));
        return true;
    });
    return complete ? shelves : Shelves();
}

std::optional<WatchProvider::Items> Kodi::localEpisodes(const QString &directory, int series) {
    std::optional<Items> found;
    readLibrary(directory, [&](QSqlDatabase &database) {
        found = readEpisodes(database, series);
        return found.has_value();
    });
    return found;
}

std::optional<WatchProvider::Items> Kodi::localSearch(const QString &directory, const QString &words, By by) {
    // The words are the user's: quoted, and with LIKE's own signs taken plainly.
    QString escaped = words;
    escaped.replace('\\', "\\\\").replace('%', "\\%").replace('_', "\\_").replace('\'', "''");
    const auto where = [&](const QString &table, const QString &id, const QString &type) {
        if (by == Genre)
            return "WHERE " + id + " IN (SELECT link.media_id FROM genre_link link JOIN genre ON genre.genre_id=link.genre_id"
                                   " WHERE link.media_type='" + type + "' AND genre.name LIKE '" + escaped + "' ESCAPE '\\')";
        return "WHERE " + table + ".c00 LIKE '%" + escaped + "%' ESCAPE '\\'";
    };
    Items found;
    const bool complete = readLibrary(directory, [&](QSqlDatabase &database) {
        const auto films = readVideos(database, false, true, where("media", "media.idMovie", "movie") + (by == Genre ? " ORDER BY f.dateAdded DESC LIMIT 60" : " ORDER BY media.c00 LIMIT 24"));
        QList<Show> shows;
        if (!films || !readShows(database, where("show", "show.idShow", "tvshow"), shows))
            return false;
        found = WatchItems::kodi(*films, false, {}, WatchItems::All) + seriesOf(shows.mid(0, 24));
        return true;
    });
    return complete ? std::optional<Items>(found) : std::nullopt;
}

QStringList Kodi::localGenres(const QString &directory) {
    QStringList names;
    readLibrary(directory, [&names](QSqlDatabase &database) {
        QSqlQuery query(database);
        if (!query.exec("SELECT DISTINCT genre.name FROM genre JOIN genre_link link ON link.genre_id=genre.genre_id"
                        " WHERE link.media_type IN ('movie','tvshow') ORDER BY genre.name"))
            return false;
        while (query.next())
            names << query.value(0).toString();
        return true;
    });
    return names;
}

bool Kodi::local() const {
    const auto host = QUrl(m_config.value("url").toString(defaultAddress())).host();
    return host == "localhost" || host == "127.0.0.1" || host == "::1";
}

void Kodi::refresh(Completion done) {
    struct Replies {
        QHash<QString, QJsonObject> found;
        bool refused = false, reached = false;
        int pending = 0;
        Items next;
    };
    const auto replies = std::make_shared<Replies>();
    const auto generation = m_generation;
    const QUrl endpoint(m_config.value("url").toString(defaultAddress()));

    const auto finish = [this, replies, endpoint, done] {
        const auto &found = replies->found;
        Shelves shelves;
        if (found.contains("episodes") && found.contains("movies"))
            shelves.watching = WatchItems::withNext(WatchItems::kodi(found["episodes"], true, endpoint)
                                                    + WatchItems::kodi(found["movies"], false, endpoint), replies->next);
        if (found.contains("films"))
            shelves.films = WatchItems::kodi(found["films"], false, endpoint, WatchItems::All);
        if (found.contains("series"))
            shelves.series = WatchItems::kodiSeries(found["series"], endpoint);
        // One round for all the pictures, then each list takes its own back.
        const auto items = [](const std::optional<Items> &list) { return list.value_or(Items()); };
        resolveArtwork(items(shelves.watching) + items(shelves.films) + items(shelves.series), endpoint, [shelves, done](const Items &all) mutable {
            qsizetype at = 0;
            for (auto *list : {&shelves.watching, &shelves.films, &shelves.series}) {
                if (!*list)
                    continue;
                const auto size = (*list)->size();
                *list = all.mid(at, size);
                at += size;
            }
            done(shelves);
        });
    };

    const auto answered = [this, replies, generation, endpoint, done, finish] {
        if (--replies->pending)
            return;
        if (generation != m_generation || replies->refused)
            return done({});
        if (!replies->reached) {
            if (!local())
                return done({});
            auto *task = new QFutureWatcher<Shelves>(this);
            connect(task, &QFutureWatcherBase::finished, this, [task, done] {
                task->deleteLater();
                done(task->result());
            });
            task->setFuture(QtConcurrent::run(localShelves, databaseFolder()));
            return;
        }
        // Kodi does not say which episode comes next: it is worked out from
        // those of each series under way.
        const auto begun = WatchItems::kodiSeries(replies->found.value("begun"), endpoint);
        if (begun.isEmpty())
            return finish();
        replies->pending = int(begun.size());
        for (const auto &series : begun) {
            episodes(series, [replies, series, finish](const std::optional<Items> &all) {
                if (all) {
                    if (auto one = WatchItems::nextEpisode(*all)) {
                        one->lastPlayed = series.lastPlayed;
                        replies->next << *one;
                    }
                }
                if (!--replies->pending)
                    finish();
            });
        }
    };

    const auto ask = [&](const QString &name, const QString &method, const QJsonArray &properties, const QString &sort, int limit, bool halfway) {
        QJsonObject params{{"properties", properties}, {"limits", QJsonObject{{"end", limit}}},
                           {"sort", QJsonObject{{"method", sort}, {"order", "descending"}}}};
        if (halfway)
            params.insert("filter", QJsonObject{{"operator", "true"}, {"field", "inprogress"}, {"value", ""}});
        ++replies->pending;
        rpc(method, params, [replies, name, answered](int status, const QJsonObject &reply) {
            replies->refused |= status == 401 || status == 403;
            replies->reached |= status != 0;
            if (reply.contains("result"))
                replies->found.insert(name, reply);
            answered();
        });
    };
    ask("episodes", "VideoLibrary.GetEpisodes", episodeProperties(), "lastplayed", 30, true);
    ask("movies", "VideoLibrary.GetMovies", {"resume", "art", "lastplayed"}, "lastplayed", 30, true);
    ask("films", "VideoLibrary.GetMovies", filmProperties(), "dateadded", 20, false);
    ask("series", "VideoLibrary.GetTVShows", seriesProperties(), "dateadded", 20, false);
    ask("begun", "VideoLibrary.GetTVShows", {"art", "lastplayed"}, "lastplayed", nextLimit, true);
}

void Kodi::episodes(const WatchItem &series, Episodes done) {
    const QUrl endpoint(m_config.value("url").toString(defaultAddress()));
    const int id = series.id.section(':', 1).toInt();
    rpc("VideoLibrary.GetEpisodes", {{"tvshowid", id}, {"properties", episodeProperties()}}, [this, endpoint, id, done](int status, const QJsonObject &reply) {
        if (reply.contains("result"))
            return done(WatchItems::kodi(reply, true, endpoint, WatchItems::All));
        if (status != 0 || !local())
            return done(std::nullopt);
        auto *task = new QFutureWatcher<std::optional<Items>>(this);
        connect(task, &QFutureWatcherBase::finished, this, [task, done] {
            task->deleteLater();
            done(task->result());
        });
        task->setFuture(QtConcurrent::run(localEpisodes, databaseFolder(), id));
    });
}

void Kodi::genres(std::function<void(QStringList)> done) {
    const auto namesIn = [](const QJsonObject &reply) {
        QStringList names;
        for (const auto &genre : reply.value("result").toObject().value("genres").toArray())
            names << genre.toObject().value("label").toString();
        return names;
    };
    rpc("VideoLibrary.GetGenres", {{"type", "movie"}}, [this, namesIn, done](int status, const QJsonObject &films) {
        if (status == 0 && local()) {
            auto *task = new QFutureWatcher<QStringList>(this);
            connect(task, &QFutureWatcherBase::finished, this, [task, done] {
                task->deleteLater();
                done(task->result());
            });
            task->setFuture(QtConcurrent::run(localGenres, databaseFolder()));
            return;
        }
        rpc("VideoLibrary.GetGenres", {{"type", "tvshow"}}, [namesIn, films, done](int, const QJsonObject &series) {
            done(namesIn(films) + namesIn(series));
        });
    });
}

void Kodi::search(const QString &words, By by, Episodes done) {
    const QUrl endpoint(m_config.value("url").toString(defaultAddress()));
    const auto ask = [words, by](const QJsonArray &properties) {
        return QJsonObject{{"properties", properties}, {"limits", QJsonObject{{"end", by == Genre ? 60 : 24}}},
                           {"filter", QJsonObject{{"field", by == Genre ? "genre" : "title"}, {"operator", by == Genre ? "is" : "contains"}, {"value", words}}}};
    };
    rpc("VideoLibrary.GetMovies", ask(filmProperties()), [this, ask, endpoint, words, by, done](int status, const QJsonObject &films) {
        if (status == 0 && local()) {
            auto *task = new QFutureWatcher<std::optional<Items>>(this);
            connect(task, &QFutureWatcherBase::finished, this, [task, done] {
                task->deleteLater();
                done(task->result());
            });
            task->setFuture(QtConcurrent::run(localSearch, databaseFolder(), words, by));
            return;
        }
        if (!films.contains("result"))
            return done(std::nullopt);
        rpc("VideoLibrary.GetTVShows", ask(seriesProperties()), [this, films, endpoint, done](int, const QJsonObject &series) {
            resolveArtwork(WatchItems::kodi(films, false, endpoint, WatchItems::All) + WatchItems::kodiSeries(series, endpoint), endpoint,
                           [done](const Items &all) { done(all); });
        });
    });
}

void Kodi::play(const WatchItem &item) { open(item, 0, true); }

// The player of the film or music now on, or -1.
void Kodi::withPlayer(std::function<void(int)> done) {
    rpc("Player.GetActivePlayers", {}, [done](int, const QJsonObject &reply) {
        for (const auto &entry : reply.value("result").toArray())
            if (const auto player = entry.toObject(); player.value("type") != "picture")
                return done(player.value("playerid").toInt(-1));
        done(-1);
    });
}

void Kodi::media(const QString &method, std::function<void(bool)> done) {
    // A Kodi elsewhere is not the window in front.
    if (!configured() || !local())
        return done(false);
    withPlayer([this, method, done](int player) {
        if (player < 0)
            return done(false);
        const auto answered = [done](int, const QJsonObject &reply) { done(reply.contains("result")); };
        if (method == "Stop")
            rpc("Player.Stop", {{"playerid", player}}, answered);
        else
            rpc("Player.PlayPause", {{"playerid", player}, {"play", method == "Play"}}, answered);
    });
}

void Kodi::start(const WatchItem &item, std::function<void(bool)> done) {
    const auto answered = [done](int, const QJsonObject &reply) { done(reply.contains("result")); };
    const bool episode = item.id.startsWith("episode:");
    const int id = item.id.section(':', 1).toInt();
    const auto open = [this, episode, id, answered] {
        rpc("Player.Open", {{"item", QJsonObject{{episode ? "episodeid" : "movieid", id}}}, {"options", QJsonObject{{"resume", true}}}}, answered);
    };
    // Left paused there, it goes on: opened again, it would start from the
    // last place Kodi wrote down, which it does only when a film is stopped.
    withPlayer([this, episode, id, answered, open](int player) {
        if (player < 0)
            return open();
        rpc("Player.GetItem", {{"playerid", player}}, [this, episode, id, player, answered, open](int, const QJsonObject &reply) {
            const auto now = reply.value("result").toObject().value("item").toObject();
            if (now.value("type") == (episode ? "episode" : "movie") && now.value("id").toInt(-1) == id)
                rpc("Player.PlayPause", {{"playerid", player}, {"play", true}}, answered);
            else
                open();
        });
    });
}

void Kodi::open(const WatchItem &item, int retries, bool mayLaunch) {
    const auto generation = m_generation;
    const auto host = QUrl(m_config.value("url").toString(defaultAddress())).host();
    rpc("JSONRPC.Ping", {}, [this, item, retries, mayLaunch, generation, host](int status, const QJsonObject &response) {
        if (generation != m_generation)
            return;
        const bool local = host == "localhost" || host == "127.0.0.1" || host == "::1";
        if (response.value("result") == "pong") {
            start(item, [this, local, mayLaunch, generation](bool started) {
                if (generation != m_generation)
                    return;
                if (!started)
                    failure(tr("Kodi could not open this video"));
                else if (local && mayLaunch && showLocalPlayer)
                    showLocalPlayer();
            });
            return;
        }
        if (status == 401 || status == 403) {
            failure(tr("Kodi rejected the username or password"));
            return;
        }
        if (mayLaunch && local && !runningKodi() && !QStandardPaths::findExecutable("kodi").isEmpty()) {
            launch(name(), {"kodi"});
            retriesAfterLaunch(item, generation);
        } else if (retries > 0) {
            QTimer::singleShot(1000, this, [this, item, retries, generation] {
                if (generation == m_generation)
                    open(item, retries - 1, false);
            });
        } else {
            failure(tr("Could not reach Kodi. Enable its web server and check the address."));
        }
    });
}

void Kodi::retriesAfterLaunch(const WatchItem &item, unsigned generation) {
    QTimer::singleShot(1000, this, [this, item, generation] {
        if (generation == m_generation)
            open(item, 20, false);
    });
}
