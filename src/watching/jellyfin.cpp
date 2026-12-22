#include "jellyfin.h"
#include "items.h"
#include "../tiles.h"

#include <QDir>
#include <QFile>
#include <QQueue>
#include <QLocalSocket>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTimer>
#include <QUuid>

namespace {

QUrl endpoint(QUrl server, const QString &path) {
    server.setPath(server.path() + path);
    return server;
}

QNetworkRequest request(const QUrl &url, const QString &token = {}) {
    QNetworkRequest result(url);
    result.setRawHeader("Authorization", "MediaBrowser Client=\"Couch\", Device=\"Couch for Omarchy\", DeviceId=\"omarchy-couch\", Version=\"1.0\"");
    if (!token.isEmpty())
        result.setRawHeader("X-Emby-Token", token.toUtf8());
    return result;
}

class Playback : public QObject {
public:
    Playback(const QUrl &server, const QString &token, const WatchItem &item, std::function<void()> finished, WatchProvider::Failure failure, QObject *parent)
        : QObject(parent), m_server(server), m_token(token), m_item(item),
          m_dir(QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation) + "/couch-mpv-XXXXXX"),
          m_session(QUuid::createUuid().toString(QUuid::Id128)), m_position(item.position),
          m_finished(std::move(finished)), m_failure(std::move(failure)) {}

    QStringList command(const QStringList &input) {
        if (!m_dir.isValid() || m_token.contains('\n') || m_token.contains('\r') || m_token.contains('"'))
            return {};
        QFile config(m_dir.filePath("mpv.conf"));
        if (!config.open(QIODevice::WriteOnly))
            return {};
        const QByteArray header = "http-header-fields=\"X-Emby-Token: " + m_token.toUtf8() + "\"\n";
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

void Jellyfin::refresh(Completion done) {
    const QUrl server(m_config.value("url").toString());
    auto url = endpoint(server, "/Users/" + m_config.value("userId").toString() + "/Items/Resume");
    // The resume DTO includes the series, episode numbers and runtime.
    // Enable user data separately to include the saved playback position.
    url.setQuery("MediaTypes=Video&Fields=SeriesPrimaryImage&EnableUserData=true&EnableImages=true&Limit=30");
    WatchHttp::request(m_network, request(url, m_config.value("token").toString()), {},
                       [server, done](int status, const QJsonObject &reply) {
        if (status < 200 || status >= 300 || !reply.value("Items").isArray())
            done(std::nullopt);
        else
            done(WatchItems::jellyfin(reply, server));
    });
}

void Jellyfin::play(const WatchItem &item) {
    auto *session = new Playback(QUrl(m_config.value("url").toString()), m_config.value("token").toString(), item, updated, failure, this);
    const auto command = session->command(mpvInput ? mpvInput() : QStringList());
    if (command.isEmpty()) {
        delete session;
        failure(tr("Could not prepare Jellyfin playback"));
        return;
    }
    launch(item.title, command);
    session->track();
}
