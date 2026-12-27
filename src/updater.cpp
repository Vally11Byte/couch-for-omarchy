#include "updater.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QProcess>
#include <QRegularExpression>

#include "session.h"

// bin/build writes this next to the build; a package's build goes without,
// and is the version CMakeLists.txt names.
#if __has_include("couch_version.h")
#include "couch_version.h"
#endif
#ifndef COUCH_SOURCE
#define COUCH_SOURCE ""
#define COUCH_COMMIT ""
#endif
#ifndef COUCH_VERSION
#define COUCH_VERSION COUCH_PROJECT_VERSION
#endif

Updater::Updater(QObject *parent) : QObject(parent), m_started(QDateTime::currentDateTime()) {
    // A while after starting, so the first look at the network is not in the
    // way of the home coming up, then every six hours. Only a Couch that can
    // update itself asks on its own; About asks when it opens.
    if (!updatable())
        return;
    m_timer.setInterval(6 * 60 * 60 * 1000);
    connect(&m_timer, &QTimer::timeout, this, &Updater::check);
    m_timer.start();
    QTimer::singleShot(60 * 1000, this, &Updater::check);
}

QString Updater::version() { return QString(COUCH_VERSION); }
QString Updater::commit() { return QString(COUCH_COMMIT); }
QString Updater::source() { return QString(COUCH_SOURCE); }

QString Updater::tagVersion(const QString &tag) {
    static const QRegularExpression release(R"(^v(\d+\.\d+\.\d+)$)");
    const auto match = release.match(tag.trimmed());
    return match.hasMatch() ? match.captured(1) : QString();
}

int Updater::compareVersions(const QString &a, const QString &b) {
    const QStringList left = a.split('.'), right = b.split('.');
    for (int i = 0; i < qMax(left.size(), right.size()); ++i) {
        const int x = left.value(i).toInt(), y = right.value(i).toInt();
        if (x != y)
            return x < y ? -1 : 1;
    }
    return 0;
}

QVariantList Updater::parseReleases(const QByteArray &json) {
    QList<QVariantMap> list;
    for (const QJsonValue &value : QJsonDocument::fromJson(json).array()) {
        const QJsonObject release = value.toObject();
        const QString version = tagVersion(release.value("tag_name").toString());
        if (version.isEmpty() || release.value("draft").toBool() || release.value("prerelease").toBool())
            continue;
        const QString name = release.value("name").toString().trimmed();
        list.append({{"version", version},
                     {"name", name.isEmpty() ? version : name},
                     {"date", QDateTime::fromString(release.value("published_at").toString(), Qt::ISODate).toLocalTime().date()},
                     {"notes", release.value("body").toString().trimmed()}});
    }
    // By version, not by GitHub's order: a fix to an old release published
    // later is still older.
    std::stable_sort(list.begin(), list.end(), [](const QVariantMap &a, const QVariantMap &b) {
        return compareVersions(a.value("version").toString(), b.value("version").toString()) > 0;
    });
    QVariantList result;
    for (const QVariantMap &release : list)
        result.append(release);
    return result;
}

bool Updater::installed() {
    return QFileInfo(QCoreApplication::applicationFilePath()).canonicalFilePath()
        == QFileInfo(QDir::homePath() + "/.local/bin/couch").canonicalFilePath();
}

bool Updater::updatable() const {
    return !version().isEmpty() && QDir(source()).exists(".git") && installed();
}

bool Updater::removable() {
    return installed() && QFileInfo(source() + "/bin/uninstall").isExecutable();
}

QString Updater::latest() const {
    return m_releases.isEmpty() ? QString() : m_releases.first().toMap().value("version").toString();
}

bool Updater::available() const {
    return updatable() && !latest().isEmpty() && compareVersions(latest(), version()) > 0;
}

QString Updater::notes(const QString &version) const {
    for (const QVariant &release : m_releases)
        if (release.toMap().value("version").toString() == version)
            return release.toMap().value("notes").toString();
    return {};
}

void Updater::check() {
    if (m_state == "loading" || !m_demoVersion.isEmpty())
        return;
    m_state = "loading";
    emit changed();
    QNetworkRequest request(QUrl("https://api.github.com/repos/" + repository() + "/releases?per_page=50"));
    request.setRawHeader("Accept", "application/vnd.github+json");
    request.setHeader(QNetworkRequest::UserAgentHeader, "Couch");
    request.setTransferTimeout(20000);
    QNetworkReply *reply = m_network.get(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        reply->deleteLater();
        if (reply->error() == QNetworkReply::NoError) {
            m_releases = parseReleases(reply->readAll());
            m_state = "ready";
        } else {
            // Offline: keep what was known, and ask again next time.
            m_state = m_releases.isEmpty() ? "failed" : "ready";
        }
        emit changed();
    });
}

void Updater::startDemo() {
    // Written the way release notes are on GitHub, which are not translated
    // either: this stands in for them.
    m_releases = parseReleases(R"([
        {"tag_name": "v0.2.0", "name": "", "published_at": "2026-12-10T10:00:00Z",
         "body": "## Home\n- Rows that open like a deck of cards: the focused card is the wide one.\n- **Release notes** in Settings, under About.\n\n## Fixes\n- The tour no longer starts behind the first-run questions."},
        {"tag_name": "v0.1.0", "name": "First release", "published_at": "2026-11-30T10:00:00Z",
         "body": "Couch for Omarchy, a TV home screen.\n\n- Install with `git clone` and `bin/install`.\n- Updates itself from GitHub releases."}
    ])");
    m_demoVersion = "0.2.0";
    m_state = "ready";
    emit changed();
}

void Updater::endDemo() {
    if (m_demoVersion.isEmpty())
        return;
    m_demoVersion.clear();
    m_releases.clear();
    m_state.clear();
    emit changed();
}

void Updater::update() {
    if (!available() || m_busy)
        return;
    m_busy = true;
    emit changed();
    auto *process = new QProcess(this);
    connect(process, &QProcess::finished, this, [this, process](int code, QProcess::ExitStatus status) {
        process->deleteLater();
        m_busy = false;
        emit changed();
        if (status == QProcess::NormalExit && code == 0)
            restart();
        else if (status == QProcess::NormalExit && code == 3)
            emit needsTerminal(source() + "/bin/install");
        else
            emit failed(tr("Could not update Couch"));
    });
    // The checkout moves to the release's tag; bin/install builds that.
    process->start("sh", {"-c",
                          "git -C \"$0\" fetch --tags --force --quiet"
                          " && git -C \"$0\" -c advice.detachedHead=false checkout --quiet \"v$1\""
                          " && \"$0/bin/install\" --update",
                          source(), latest()});
}

void Updater::installFinished() {
    // bin/install replaced the installed copy since this Couch started.
    if (QFileInfo(QDir::homePath() + "/.local/bin/couch").lastModified() > m_started)
        restart();
}

void Updater::restart() {
    // Under the autostart service systemd restarts it; otherwise a shell
    // waits for this Couch to be gone, then starts the new one.
    if (qEnvironmentVariableIsSet("INVOCATION_ID"))
        QProcess::startDetached("systemctl", {"--user", "restart", "couch.service"});
    else
        QProcess::startDetached("sh", {"-c", "sleep 1; exec \"$0\"", Session::program()});
    QCoreApplication::quit();
}
