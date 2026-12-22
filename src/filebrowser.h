#pragma once

#include <QHash>
#include <QObject>
#include <QQueue>
#include <QUrl>
#include <QVariantList>

class QFileInfo;
class QProcess;

class FileBrowser : public QObject {
    Q_OBJECT
public:
    explicit FileBrowser(QObject *parent = nullptr);

    static QString kind(const QFileInfo &file);
    static bool foldersFirst(const QFileInfo &left, const QFileInfo &right);
    static QString thumbnailPath(const QFileInfo &file, const QString &cache);
    static QVariantList entries(const QString &path);

    Q_INVOKABLE QVariantList places() const;
    Q_INVOKABLE quint64 list(const QString &path);
    Q_INVOKABLE void thumbnail(const QString &path);
    QStringList mpvInputArguments() const;
    Q_INVOKABLE QStringList playCommand(const QString &path, bool music);

signals:
    void listed(const QString &path, const QVariantList &entries, bool readable, quint64 requestId);
    void thumbnailReady(const QString &path, const QUrl &source);

private:
    void nextThumbnail();
    QString m_thumbnailer;
    QString m_cache;
    QQueue<QString> m_queue;
    QHash<QString, QUrl> m_thumbnails;
    QProcess *m_job = nullptr;
    quint64 m_listRevision = 0;
    bool m_gamepad = false;
};
