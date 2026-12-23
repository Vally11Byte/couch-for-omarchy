#include "filebrowser.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QMimeDatabase>
#include <QProcess>
#include <QSaveFile>
#include <QStandardPaths>
#include <QTemporaryFile>
#include <QTimer>
#include <QtConcurrentRun>
#include <algorithm>

FileBrowser::FileBrowser(QObject *parent)
    : QObject(parent), m_thumbnailer(QStandardPaths::findExecutable("ffmpegthumbnailer")),
      m_cache(qEnvironmentVariable("XDG_CACHE_HOME", QDir::homePath() + "/.cache") + "/couch/thumbs") {
    auto *probe = new QProcess(this);
    connect(probe, &QProcess::finished, this, [this, probe](int code) {
        m_gamepad = code == 0 && probe->readAllStandardOutput().contains("--input-gamepad");
        probe->deleteLater();
    });
    connect(probe, &QProcess::errorOccurred, probe, &QObject::deleteLater);
    QTimer::singleShot(5000, probe, [probe] { probe->kill(); });
    probe->start("mpv", {"--no-config", "--list-options"});
}

QString FileBrowser::kind(const QFileInfo &file) {
    if (file.isDir())
        return "folder";
    static const QMimeDatabase types;
    const QString name = types.mimeTypeForFile(file, QMimeDatabase::MatchExtension).name();
    for (const QString type : {"image", "video", "audio"})
        if (name.startsWith(type + '/'))
            return type;
    return "other";
}

bool FileBrowser::foldersFirst(const QFileInfo &left, const QFileInfo &right) {
    if (left.isDir() != right.isDir())
        return left.isDir();
    const int order = QString::compare(left.fileName(), right.fileName(), Qt::CaseInsensitive);
    return order == 0 ? left.fileName() < right.fileName() : order < 0;
}

QString FileBrowser::thumbnailPath(const QFileInfo &file, const QString &cache) {
    // Replacing or editing a video invalidates its thumbnail.
    const QByteArray key = file.absoluteFilePath().toUtf8() + '\0' + QByteArray::number(file.size()) +
        '\0' + QByteArray::number(file.lastModified().toMSecsSinceEpoch());
    return QDir(cache).filePath(QString::fromLatin1(QCryptographicHash::hash(key, QCryptographicHash::Sha256).toHex()) + ".jpg");
}

QVariantList FileBrowser::entries(const QString &path) {
    auto files = QDir(path).entryInfoList(QDir::Dirs | QDir::Files | QDir::NoDotAndDotDot, QDir::NoSort);
    std::sort(files.begin(), files.end(), foldersFirst);
    QVariantList result;
    result.reserve(files.size());
    for (const auto &file : files) {
        const auto path = file.absoluteFilePath();
        result.append(QVariantMap{{"name", file.fileName()}, {"path", path},
                                  {"url", QUrl::fromLocalFile(path)}, {"kind", kind(file)}});
    }
    return result;
}

QVariantList FileBrowser::places() const {
    QVariantList result;
    const auto add = [&result](const QString &name, QStandardPaths::StandardLocation location) {
        const auto path = QStandardPaths::writableLocation(location);
        if (!path.isEmpty() && QFileInfo(path).isDir())
            result.append(QVariantMap{{"name", name}, {"path", path}, {"kind", "folder"}});
    };
    add(tr("Home folder"), QStandardPaths::HomeLocation);
    add(tr("Videos"), QStandardPaths::MoviesLocation);
    add(tr("Music"), QStandardPaths::MusicLocation);
    add(tr("Pictures"), QStandardPaths::PicturesLocation);
    add(tr("Downloads"), QStandardPaths::DownloadLocation);
    return result;
}

quint64 FileBrowser::list(const QString &path) {
    const auto requestId = ++m_listRevision;
    m_queue.clear();
    m_thumbnails.clear();
    using Listing = QPair<QVariantList, bool>;
    auto *task = new QFutureWatcher<Listing>(this);
    connect(task, &QFutureWatcher<Listing>::finished, this, [this, task, path, requestId] {
        const auto listing = task->result();
        task->deleteLater();
        if (requestId == m_listRevision)
            emit listed(path, listing.first, listing.second, requestId);
    });
    task->setFuture(QtConcurrent::run([path]() -> Listing {
        const QFileInfo directory(path);
        const bool readable = directory.isDir() && directory.isReadable();
        return {readable ? entries(path) : QVariantList(), readable};
    }));
    return requestId;
}


void FileBrowser::thumbnail(const QString &path) {
    if (m_thumbnailer.isEmpty())
        return;
    const QUrl existing = m_thumbnails.value(path);
    if (!existing.isEmpty()) {
        emit thumbnailReady(path, existing);
        return;
    }
    if ((!m_job || m_job->property("path") != path) && !m_queue.contains(path)) {
        m_queue.enqueue(path);
        nextThumbnail();
    }
}

void FileBrowser::nextThumbnail() {
    if (m_job || m_queue.isEmpty())
        return;
    const QString path = m_queue.dequeue();
    const QString target = thumbnailPath(QFileInfo(path), m_cache);
    if (QFileInfo(target).size() > 0) {
        const auto url = QUrl::fromLocalFile(target);
        m_thumbnails.insert(path, url);
        emit thumbnailReady(path, url);
        QTimer::singleShot(0, this, &FileBrowser::nextThumbnail);
        return;
    }
    if (!QDir().mkpath(m_cache)) {
        m_queue.clear();
        return;
    }
    m_job = new QProcess(this);
    m_job->setProperty("path", path);
    auto *temporary = new QTemporaryFile(m_cache + "/pending-XXXXXX.jpg", m_job);
    if (!temporary->open()) {
        m_job->deleteLater();
        m_job = nullptr;
        QTimer::singleShot(0, this, &FileBrowser::nextThumbnail);
        return;
    }
    temporary->close();
    const auto finish = [this, temporary, path, target](bool success) {
        if (success && QFileInfo(temporary->fileName()).size() > 0 &&
            (temporary->rename(target) || QFileInfo(target).size() > 0)) {
            if (temporary->fileName() == target)
                temporary->setAutoRemove(false);
            const auto url = QUrl::fromLocalFile(target);
            m_thumbnails.insert(path, url);
            emit thumbnailReady(path, url);
        }
        m_job->deleteLater();
        m_job = nullptr;
        nextThumbnail();
    };
    connect(m_job, &QProcess::finished, this, [finish](int code, QProcess::ExitStatus status) {
        finish(status == QProcess::NormalExit && code == 0);
    });
    connect(m_job, &QProcess::errorOccurred, this, [finish](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart)
            finish(false);
    });
    QTimer::singleShot(10000, m_job, [job = m_job] { job->kill(); });
    m_job->start(m_thumbnailer, {"-i", path, "-o", temporary->fileName(), "-s", "320", "-t", "10%", "-f", "jpeg"});
}

QStringList FileBrowser::playCommand(const QString &path, bool music) {
    QStringList command{"mpv"};
    if (music)
        command << "--force-window=immediate" << "--audio-display=embedded-first";
    return command + mpvInputArguments() + QStringList{"--", path};
}

QStringList FileBrowser::mpvInputArguments() const {
    if (!m_gamepad)
        return {};
    const QString dir = qEnvironmentVariable("XDG_DATA_HOME", QDir::homePath() + "/.local/share") + "/couch";
    if (!QDir().mkpath(dir))
        return {};
    QSaveFile input(dir + "/mpv-input.conf");
    // Select and Start are left to Couch's return gesture.
    const QByteArray bindings =
        "GAMEPAD_ACTION_DOWN cycle pause\n"
        "GAMEPAD_DPAD_LEFT seek -10\nGAMEPAD_DPAD_RIGHT seek 10\n"
        "GAMEPAD_ACTION_UP cycle sub\nGAMEPAD_ACTION_LEFT cycle audio\n"
        "GAMEPAD_ACTION_RIGHT quit\n"
        // A remote's OK arrives as Enter, which mpv keeps for playlists.
        "ENTER cycle pause\nKP_ENTER cycle pause\n";
    if (!input.open(QIODevice::WriteOnly) || input.write(bindings) != bindings.size() || !input.commit())
        return {};
    return {"--input-gamepad=yes", "--input-conf=" + input.fileName()};
}
