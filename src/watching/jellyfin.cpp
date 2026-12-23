#include "jellyfin.h"
#include "items.h"
#include "../tiles.h"

#include <QRegularExpression>
#include <QDir>
#include <QFile>
#include <QQueue>
#include <QLocalSocket>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTimer>
#include <QUuid>
#include <memory>

namespace {

QUrl endpoint(QUrl server, const QString &path) {
    server.setPath(server.path() + path);
    return server;
}

QNetworkRequest request(const QUrl &url, const QString &token = {}) {
    QNetworkRequest result(url);
    result.setRawHeader("Authorization", Jellyfin::authorization(token));
    return result;
}

class Playback : public QObject {
public:
    Playback(const QUrl &server, const QString &token, const WatchItem &item, std::function<void()> finished, WatchProvider::Failure failure, QObject *parent)
        : QObject(parent), m_server(server), m_token(token), m_item(item),
          m_dir(QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation) + "/couch-mpv-XXXXXX"),
          m_session(QUuid::createUuid().toString(QUuid::Id128)), m_position(item.position),
          m_finished(std::move(finished)), m_failure(std::move(failure)) {}

    QList<QJsonArray> subtitles;

    QStringList command(const QStringList &input) {
        if (!m_dir.isValid() || m_token.contains('\n') || m_token.contains('\r') || m_token.contains('"') || m_token.contains('\'') || m_token.contains(','))
            return {};
        QFile config(m_dir.filePath("mpv.conf"));
        if (!config.open(QIODevice::WriteOnly))
            return {};
        // The token alone: mpv splits this option at commas.
        const QByteArray header = "http-header-fields='Authorization: MediaBrowser Token=\"" + m_token.toUtf8() + "\"'\n";
        if (config.write(header) != header.size() || !config.flush())
            return {};

        auto stream = endpoint(m_server, "/Videos/" + m_item.id + "/stream");
        stream.setQuery("static=true&PlaySessionId=" + m_session);
        return QStringList{"mpv", "--include=" + config.fileName(),
                           "--start=" + QString::number(m_position, 'f', 3),
                           "--input-ipc-server=" + m_dir.filePath("ipc")}
            + input + QStringList{"--", stream.toString(QUrl::FullyEncoded)};
    }

    void track() {
        connect(&m_socket, &QLocalSocket::connected, this, [this] {
            m_started = true;
            m_socket.write("{\"command\":[\"observe_property\",1,\"time-pos\"]}\n"
                           "{\"command\":[\"observe_property\",2,\"pause\"]}\n");
        });
        connect(&m_socket, &QLocalSocket::readyRead, this, [this] {
            while (m_socket.canReadLine()) {
                const auto message = QJsonDocument::fromJson(m_socket.readLine()).object();
                const auto name = message.value("name").toString();
                if (name == "time-pos" && message.value("data").isDouble()) {
                    m_position = message.value("data").toDouble();
                    if (!m_reported) {
                        m_reported = true;
                        report("Playing");
                        // mpv takes them only once the film is open.
                        for (const auto &subtitle : subtitles)
                            m_socket.write(QJsonDocument(QJsonObject{{"command", subtitle}}).toJson(QJsonDocument::Compact) + '\n');
                    }
                } else if (name == "pause" && message.value("data").isBool())
                    m_paused = message.value("data").toBool();
                else if (message.value("event") == "end-file" && message.value("reason") == "eof" && m_item.duration > 0)
                    m_position = m_item.duration;
            }
        });
        connect(&m_socket, &QLocalSocket::disconnected, this, [this] {
            if (m_started) {
                m_timer.stop();
                if (m_reported)
                    report("Playing/Stopped");
                else
                    deleteLater();
            }
        });
        connect(&m_timer, &QTimer::timeout, this, [this] {
            if (m_started) {
                if (m_reported && ++m_ticks % 10 == 0)
                    report("Playing/Progress");
            } else if (++m_attempts > 30) {
                deleteLater();
            } else if (m_socket.state() == QLocalSocket::UnconnectedState) {
                m_socket.connectToServer(m_dir.filePath("ipc"));
            }
        });
        m_timer.start(1000);
    }

private:
    void report(const QString &event) {
        m_reports.enqueue({event, {{"ItemId", m_item.id}, {"PlaySessionId", m_session}, {"IsPaused", m_paused},
                                   {"PositionTicks", qRound64(qMax(0.0, m_position) * 10000000)}}});
        if (m_reports.size() == 1)
            sendReport();
    }

    void sendReport() {
        const auto event = m_reports.head().first;
        // Sending reports in order prevents a delayed progress request from
        // restoring an older position after the final report.
        WatchHttp::request(m_network, request(endpoint(m_server, "/Sessions/" + event), m_token),
                           m_reports.head().second, [this, event](int status, const QJsonObject &) {
            m_reports.dequeue();
            if (event == "Playing/Stopped") {
                if (status >= 200 && status < 300)
                    m_finished();
                else if (m_failure)
                    m_failure(Jellyfin::tr("Jellyfin could not save the final playback position"));
                deleteLater();
            } else if (!m_reports.isEmpty()) {
                sendReport();
            }
        });
    }

    QUrl m_server;
    QString m_token;
    WatchItem m_item;
    QTemporaryDir m_dir;
    QString m_session;
    double m_position;
    std::function<void()> m_finished;
    WatchProvider::Failure m_failure;
    QQueue<QPair<QString, QJsonObject>> m_reports;
    QNetworkAccessManager m_network;
    QLocalSocket m_socket;
    QTimer m_timer;
    int m_attempts = 0;
    int m_ticks = 0;
    bool m_started = false;
    bool m_reported = false;
    bool m_paused = false;
};

}

// The token goes in here: Jellyfin 12 refuses the older X-Emby-Token header.
QByteArray Jellyfin::authorization(const QString &token) {
    QByteArray value = "MediaBrowser Client=\"Couch\", Device=\"Couch for Omarchy\", DeviceId=\"omarchy-couch\", Version=\"1.0\"";
    if (!token.isEmpty())
        value += ", Token=\"" + token.toUtf8() + '"';
    return value;
}

void Jellyfin::configure(const QJsonObject &config) { m_config = config; }

bool Jellyfin::configured() const {
    return Tiles::validUrl(m_config.value("url").toString()) &&
           !m_config.value("userId").toString().isEmpty() && !m_config.value("token").toString().isEmpty();
}

void Jellyfin::signIn(const QString &server, const QString &user, const QString &password,
                     std::function<void(QJsonObject, QString)> done) {
    QUrl url(server.trimmed());
    if (!Tiles::validUrl(url.toString()) || !url.userInfo().isEmpty()) {
        done({}, tr("Enter a valid HTTP or HTTPS address"));
        return;
    }
    url = url.adjusted(QUrl::StripTrailingSlash | QUrl::RemoveQuery | QUrl::RemoveFragment);
    WatchHttp::request(m_network, request(endpoint(url, "/Users/AuthenticateByName")),
                       {{"Username", user}, {"Pw", password}}, [url, done](int status, const QJsonObject &reply) {
        const auto token = reply.value("AccessToken").toString();
        const auto id = reply.value("User").toObject().value("Id").toString();
        if (status == 401 || status == 403)
            done({}, tr("Jellyfin rejected the username or password"));
        else if (status == 0)
            done({}, tr("Could not reach Jellyfin"));
        else if (token.isEmpty() || id.isEmpty())
            done({}, tr("Jellyfin sign-in failed"));
        else
            done({{"url", url.toString()}, {"token", token}, {"userId", id}}, {});
    });
}

void Jellyfin::get(const QString &path, const QString &query, WatchHttp::Response done) {
    auto url = endpoint(QUrl(m_config.value("url").toString()), path);
    url.setQuery(query);
    WatchHttp::request(m_network, request(url, m_config.value("token").toString()), {}, std::move(done));
}

void Jellyfin::refresh(Completion done) {
    struct Lists {
        std::optional<Items> halfway, next, films, series;
        int pending = 4;
    };
    const auto lists = std::make_shared<Lists>();
    const QUrl server(m_config.value("url").toString());
    const QString user = m_config.value("userId").toString();
    const auto ask = [&](const QString &path, const QString &query, WatchItems::Which which, std::optional<Items> Lists::*list) {
        get(path, query, [=](int status, const QJsonObject &reply) {
            if (status >= 200 && status < 300 && reply.value("Items").isArray())
                (*lists).*list = WatchItems::jellyfin(reply, server, which);
            if (--lists->pending)
                return;
            Shelves shelves{lists->halfway, lists->films, lists->series};
            if (shelves.watching && lists->next)
                shelves.watching = WatchItems::withNext(*shelves.watching, *lists->next);
            done(shelves);
        });
    };
    // The resume DTO includes the series, episode numbers and runtime.
    // Enable user data separately to include the saved playback position.
    const QString common = "EnableUserData=true&EnableImages=true&EnableTotalRecordCount=false";
    ask("/Users/" + user + "/Items/Resume", "MediaTypes=Video&Fields=SeriesPrimaryImage&Limit=30&" + common, WatchItems::Halfway, &Lists::halfway);
    ask("/Shows/NextUp", "UserId=" + user + "&EnableResumable=false&Limit=10&" + common, WatchItems::All, &Lists::next);
    const QString newest = "Recursive=true&SortOrder=Descending&Limit=20&" + common;
    ask("/Users/" + user + "/Items", "IncludeItemTypes=Movie&SortBy=DateCreated&Fields=DateCreated&" + newest, WatchItems::All, &Lists::films);
    ask("/Users/" + user + "/Items", "IncludeItemTypes=Series&SortBy=DateLastContentAdded,DateCreated&Fields=DateCreated,DateLastMediaAdded&" + newest,
        WatchItems::All, &Lists::series);
}

void Jellyfin::episodes(const WatchItem &series, Episodes done) {
    const QUrl server(m_config.value("url").toString());
    get("/Shows/" + series.id + "/Episodes", "UserId=" + m_config.value("userId").toString() + "&IsMissing=false&EnableUserData=true",
        [server, done](int status, const QJsonObject &reply) {
        if (status < 200 || status >= 300 || !reply.value("Items").isArray())
            done(std::nullopt);
        else
            done(WatchItems::jellyfin(reply, server, WatchItems::All));
    });
}

void Jellyfin::genres(std::function<void(QStringList)> done) {
    get("/Genres", "UserId=" + m_config.value("userId").toString() + "&IncludeItemTypes=Movie,Series&Recursive=true&EnableImages=false",
        [done](int, const QJsonObject &reply) {
        QStringList names;
        for (const auto &genre : reply.value("Items").toArray())
            names << genre.toObject().value("Name").toString();
        done(names);
    });
}

void Jellyfin::search(const QString &words, By by, Episodes done) {
    const QUrl server(m_config.value("url").toString());
    get("/Users/" + m_config.value("userId").toString() + "/Items",
        "Recursive=true&IncludeItemTypes=Movie,Series&EnableUserData=true&EnableImages=true&EnableTotalRecordCount=false&"
            + QString(by == Genre ? "Limit=60&SortBy=DateCreated&SortOrder=Descending&Genres=" : "Limit=24&SearchTerm=") + QString::fromLatin1(QUrl::toPercentEncoding(words)),
        [server, done](int status, const QJsonObject &reply) {
        if (status < 200 || status >= 300 || !reply.value("Items").isArray())
            done(std::nullopt);
        else
            done(WatchItems::jellyfin(reply, server, WatchItems::All));
    });
}

void Jellyfin::library(bool series, Episodes done) {
    const QUrl server(m_config.value("url").toString());
    get("/Users/" + m_config.value("userId").toString() + "/Items",
        QString("Recursive=true&IncludeItemTypes=") + (series ? "Series" : "Movie")
            + "&Fields=DateCreated,DateLastMediaAdded,Genres&EnableUserData=true&EnableImages=true&EnableTotalRecordCount=false",
        [server, done](int status, const QJsonObject &reply) {
        if (status < 200 || status >= 300 || !reply.value("Items").isArray())
            done(std::nullopt);
        else
            done(WatchItems::jellyfin(reply, server, WatchItems::All));
    });
}

void Jellyfin::details(const WatchItem &item, std::function<void(WatchDetails)> done) {
    auto backdrop = endpoint(QUrl(m_config.value("url").toString()), "/Items/" + item.id + "/Images/Backdrop/0");
    backdrop.setQuery("maxWidth=1920");
    get("/Users/" + m_config.value("userId").toString() + "/Items/" + item.id, {}, [backdrop, done](int, const QJsonObject &reply) {
        WatchDetails details;
        details.plot = reply.value("Overview").toString();
        details.rating = reply.value("CommunityRating").toDouble();
        if (const auto progress = reply.value("UserData").toObject(); !progress.isEmpty()) {
            details.position = progress.value("PlaybackPositionTicks").toDouble() / 10000000;
            details.watched = progress.value("Played").toBool();
        }
        if (!reply.value("BackdropImageTags").toArray().isEmpty())
            details.backdrop = backdrop;
        done(details);
    });
}

void Jellyfin::setWatched(const WatchItem &item, bool watched, std::function<void(bool)> done) {
    auto call = request(endpoint(QUrl(m_config.value("url").toString()),
                                 "/Users/" + m_config.value("userId").toString() + "/PlayedItems/" + item.id), m_config.value("token").toString());
    call.setTransferTimeout(5000);
    call.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    auto *reply = watched ? m_network.post(call, QByteArray()) : m_network.deleteResource(call);
    connect(reply, &QNetworkReply::finished, this, [reply, done] {
        reply->deleteLater();
        done(reply->error() == QNetworkReply::NoError);
    });
}

QString Jellyfin::playing(const QString &command) {
    static const QRegularExpression stream("^command:\"mpv\" .*/Videos/([^/\"]+)/stream\\?static=true&PlaySessionId=[^\"]*\"$");
    return stream.match(command).captured(1);
}

void Jellyfin::play(const WatchItem &item) {
    // Subtitles in files of their own are not in the video's stream: the
    // server lists them. Without its answer the film plays all the same.
    const QUrl server(m_config.value("url").toString());
    get("/Users/" + m_config.value("userId").toString() + "/Items/" + item.id, {}, [this, item, server](int, const QJsonObject &reply) {
        start(item, WatchItems::subtitleCommands(reply, server));
    });
}

void Jellyfin::start(const WatchItem &item, const QList<QJsonArray> &subtitles) {
    auto *session = new Playback(QUrl(m_config.value("url").toString()), m_config.value("token").toString(), item, updated, failure, this);
    session->subtitles = subtitles;
    const auto command = session->command(mpvInput ? mpvInput() : QStringList());
    if (command.isEmpty()) {
        delete session;
        failure(tr("Could not prepare Jellyfin playback"));
        return;
    }
    launch(item.title, command);
    session->track();
}
