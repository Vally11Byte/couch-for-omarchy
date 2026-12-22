#pragma once

#include <QLocale>
#include <QFileSystemWatcher>
#include <QObject>
#include <QTimer>
#include <QVariantList>

// USB sticks and other removable drives, as Omarchy mounts them (udiskie,
// under /run/media/<user>). Each is { name, path, device }; they come and
// go with the mounts.
class Drives : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList list READ list NOTIFY changed)

public:
    explicit Drives(const QString &mediaDirectory = {}, QObject *parent = nullptr);

    QVariantList list() const { return m_list; }

    // Unmounts the drive and powers the device off so it can be pulled out;
    // says how it went through ejected() or ejectFailed().
    Q_INVOKABLE void mount(const QString &device);
    Q_INVOKABLE void eject(const QString &path);

    // The mounts under a directory. Tests pass requireMount = false, since a
    // temporary folder is not a mount point.
    static QVariantList scan(const QString &directory, bool requireMount = true);
    // "/dev/sdb1" -> "/dev/sdb", "/dev/nvme0n1p2" -> "/dev/nvme0n1".
    static QString parentDevice(const QString &device);
    // A drive's size the way its maker prints it: "32 GB", "1,5 TB".
    static QString sizeLabel(qint64 bytes, const QLocale &locale = QLocale());

signals:
    void changed();
    void added(const QString &name);
    void ejected(const QString &name);
    void ejectFailed(const QString &name);
    void mounted(const QString &name, const QString &path);
    void mountFailed(const QString &name);
    void unmounted(const QString &name);

private slots:
    void scheduleRefresh();

private:
    void refresh();
    void publish(const QVariantList &discovered);
    void watch();

    QString m_media;     // /run/media
    QString m_directory; // /run/media/<user>
    QVariantList m_list;
    QFileSystemWatcher m_watcher;
    QTimer m_debounce, m_poll;
    QVariantList m_discovered;
    bool m_systemDrives = false, m_queryPending = false, m_actionPending = false;
};
