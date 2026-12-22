#include "kodi.h"
#include "items.h"
#include "../tiles.h"

#include <QCryptographicHash>
#include <QDir>
#include <QSaveFile>
#include <memory>
#include <QFile>
#include <QStandardPaths>
#include <QFutureWatcher>
#include <QJsonArray>
#include <QRegularExpression>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QTimer>
#include <QUuid>
#include <QtConcurrentRun>

namespace {

std::optional<WatchProvider::Items> localLibrary() {
    const QDir directory(QDir::homePath() + "/.kodi/userdata/Database");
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
        return {};

    const auto connection = QUuid::createUuid().toString();
    WatchProvider::Items items;
    bool complete = true;
    {
        auto database = QSqlDatabase::addDatabase("QSQLITE", connection);
        database.setConnectOptions("QSQLITE_OPEN_READONLY;QSQLITE_BUSY_TIMEOUT=1000");
        database.setDatabaseName(path);
        complete = database.open();
        if (complete) {
            for (bool episodes : {false, true}) {
                const QString type = episodes ? "episode" : "movie";
                const QString id = episodes ? "idEpisode" : "idMovie";
                QSqlQuery query(database);
                // Resume bookmarks are per file. Kodi's other bookmarks
                // include chapters and manually saved positions.
                const QString details = episodes
                    ? ", show.c00, media.c12, media.c13"
                    : ", '', -1, -1";
                const QString shows = episodes ? " LEFT JOIN tvshow show ON show.idShow=media.idShow" : "";
                complete = query.exec("SELECT media." + id + ", media.c00, f.lastPlayed, b.timeInSeconds, b.totalTimeInSeconds,"
                           " (SELECT url FROM art WHERE media_id=media." + id +
                           " AND media_type='" + type + "' ORDER BY CASE type WHEN 'thumb' THEN 0 WHEN 'poster' THEN 1 ELSE 2 END LIMIT 1)"
                           + details + " FROM " + type + " media JOIN files f ON f.idFile=media.idFile"
                           " JOIN bookmark b ON b.idFile=f.idFile AND b.type=1" + shows +
                           " WHERE b.timeInSeconds>0 ORDER BY f.lastPlayed DESC LIMIT 30");
                if (!complete)
                    break;
                QJsonArray entries;
                while (query.next()) {
                    entries.append(QJsonObject{
                        {episodes ? "episodeid" : "movieid", query.value(0).toInt()},
                        {"label", query.value(1).toString()}, {"lastplayed", query.value(2).toString()},
                        {"resume", QJsonObject{{"position", query.value(3).toDouble()}, {"total", query.value(4).toDouble()}}},
                        {"art", QJsonObject{{"thumb", query.value(5).toString()}}},
                        {"showtitle", query.value(6).toString()}, {"season", query.value(7).toInt()},
                        {"episode", query.value(8).toInt()}
                    });
                }
                items += WatchItems::kodi({{"result", QJsonObject{{episodes ? "episodes" : "movies", entries}}}}, episodes);
            }
        }
    }
    QSqlDatabase::removeDatabase(connection);
    return complete ? std::optional<WatchProvider::Items>(std::move(items)) : std::nullopt;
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

void Kodi::resolveArtwork(Items items, const QUrl &endpoint, Completion done) {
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
            const auto type = reply->header(QNetworkRequest::ContentTypeHeader).toString();
            if (reply->error() == QNetworkReply::NoError && type.startsWith("image/")) {
                const auto image = reply->readAll();
                QSaveFile file(path);
                if (!image.isEmpty() && file.open(QIODevice::WriteOnly) && file.write(image) == image.size() && file.commit())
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

void Kodi::refresh(Completion done) {
    const auto generation = m_generation;
    const QUrl endpoint(m_config.value("url").toString(defaultAddress()));
    const QJsonObject common{{"filter", QJsonObject{{"operator", "true"}, {"field", "inprogress"}, {"value", ""}}},
                             {"limits", QJsonObject{{"end", 30}}},
                             {"sort", QJsonObject{{"method", "lastplayed"}, {"order", "descending"}}}};
    auto episodes = common;
    episodes.insert("properties", QJsonArray{"resume", "showtitle", "season", "episode", "art", "lastplayed"});
    rpc("VideoLibrary.GetEpisodes", episodes, [this, done, common, endpoint, generation](int firstStatus, const QJsonObject &first) {
        if (generation != m_generation)
            return done({});
        auto movies = common;
        movies.insert("properties", QJsonArray{"resume", "art", "lastplayed"});
        rpc("VideoLibrary.GetMovies", movies, [this, done, first, firstStatus, endpoint, generation](int status, const QJsonObject &reply) {
            if (generation != m_generation)
                return done({});
            if (firstStatus == 401 || status == 401 || firstStatus == 403 || status == 403)
                return done({});
            if (first.contains("result") && reply.contains("result"))
                return resolveArtwork(WatchItems::kodi(first, true, endpoint) + WatchItems::kodi(reply, false, endpoint), endpoint, done);
            if (firstStatus != 0 || status != 0 ||
                (endpoint.host() != "localhost" && endpoint.host() != "127.0.0.1" && endpoint.host() != "::1"))
                return done({});
            auto *task = new QFutureWatcher<std::optional<Items>>(this);
            connect(task, &QFutureWatcherBase::finished, this, [task, done] {
                task->deleteLater();
                done(task->result());
            });
            task->setFuture(QtConcurrent::run(localLibrary));
        });
    });
}

void Kodi::play(const WatchItem &item) { open(item, 0, true); }

void Kodi::open(const WatchItem &item, int retries, bool mayLaunch) {
    const auto generation = m_generation;
    const auto host = QUrl(m_config.value("url").toString(defaultAddress())).host();
    rpc("JSONRPC.Ping", {}, [this, item, retries, mayLaunch, generation, host](int status, const QJsonObject &response) {
        if (generation != m_generation)
            return;
        const bool local = host == "localhost" || host == "127.0.0.1" || host == "::1";
        if (response.value("result") == "pong") {
            const QString key = item.id.startsWith("episode:") ? "episodeid" : "movieid";
            rpc("Player.Open", {{"item", QJsonObject{{key, item.id.section(':', 1).toInt()}}},
                                {"options", QJsonObject{{"resume", true}}}},
                [this, local, mayLaunch, generation](int, const QJsonObject &reply) {
                    if (generation != m_generation)
                        return;
                    if (!reply.contains("result"))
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
