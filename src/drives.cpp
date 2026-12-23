#include "drives.h"

#include <QDir>
#include <QDBusConnection>
#include <QDBusMetaType>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDBusObjectPath>
#include <functional>
#include <QFileInfo>
#include <QLocale>
#include <QProcess>
#include <QRegularExpression>
#include <QSet>
#include <QStorageInfo>
#include <QVariantMap>

using DiskInterfaces = QMap<QString, QVariantMap>;
using DiskObjects = QMap<QDBusObjectPath, DiskInterfaces>;

namespace {
const QString service = QStringLiteral("org.freedesktop.UDisks2");
const QString objectRoot = QStringLiteral("/org/freedesktop/UDisks2");

void diskCommand(QObject *context, const QStringList &args, std::function<void(bool)> done) {
    auto *process = new QProcess(context);
    auto finish = [process, done](bool success) {
        process->deleteLater();
        done(success);
    };
    QObject::connect(process, &QProcess::finished, context, [finish](int code, QProcess::ExitStatus status) {
        finish(code == 0 && status == QProcess::NormalExit);
    });
    QObject::connect(process, &QProcess::errorOccurred, context, [finish](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart)
            finish(false);
    });
    QTimer::singleShot(15000, process, [process] { process->kill(); });
    process->start("udisksctl", args + QStringList{"--no-user-interaction"});
}

QVariantList removableVolumes(const DiskObjects &objects) {
    QVariantList volumes;
    for (const auto &interfaces : objects) {
        const auto block = interfaces.value(service + ".Block");
        if (!interfaces.contains(service + ".Filesystem") || block.value("HintIgnore").toBool()
            || block.value("HintSystem").toBool())
            continue;
        const auto drivePath = qdbus_cast<QDBusObjectPath>(block.value("Drive"));
        const auto drive = objects.value(drivePath).value(service + ".Drive");
        if (drive.value("ConnectionBus").toString() != "usb"
            && !drive.value("Removable").toBool() && !drive.value("MediaRemovable").toBool())
            continue;
        const auto bytes = block.value("PreferredDevice").toByteArray();
        const QString device = QString::fromUtf8(bytes.constData());
        if (!device.startsWith("/dev/"))
            continue;
        const auto mounts = qdbus_cast<QList<QByteArray>>(interfaces.value(service + ".Filesystem").value("MountPoints"));
        const QString label = block.value("IdLabel").toString();
        volumes << QVariantMap{{"device", device}, {"path", QString()}, {"mounted", !mounts.isEmpty()},
                               {"name", label.isEmpty() ? QFileInfo(device).fileName() : label},
                               {"size", Drives::sizeLabel(qint64(block.value("Size").toULongLong()))}};
    }
    return volumes;
}

bool diskMounted(const QString &disk) {
    for (const auto &mount : QStorageInfo::mountedVolumes()) {
        const QString path = QString::fromUtf8(mount.device());
        const QString resolved = QFileInfo(path).canonicalFilePath();
        if (Drives::parentDevice(resolved.isEmpty() ? path : resolved) == disk)
            return true;
    }
    return false;
}
}

Drives::Drives(const QString &mediaDirectory, QObject *parent)
    : QObject(parent), m_media(mediaDirectory.isEmpty() ? QStringLiteral("/run/media") : mediaDirectory) {
    m_directory = m_media + "/" + qEnvironmentVariable("USER");
    // A mount shows up as a folder a moment before it is ready; wait a beat.
    m_debounce.setSingleShot(true);
    m_debounce.setInterval(400);
    connect(&m_debounce, &QTimer::timeout, this, &Drives::refresh);
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, &m_debounce, qOverload<>(&QTimer::start));
    m_systemDrives = mediaDirectory.isEmpty();
    if (m_systemDrives) {
        qDBusRegisterMetaType<DiskInterfaces>();
        qDBusRegisterMetaType<DiskObjects>();
        auto bus = QDBusConnection::systemBus();
        for (const QString &signal : {QString("InterfacesAdded"), QString("InterfacesRemoved")})
            bus.connect(service, objectRoot, "org.freedesktop.DBus.ObjectManager", signal, this, SLOT(scheduleRefresh()));
        bus.connect(service, {}, "org.freedesktop.DBus.Properties", "PropertiesChanged", this, SLOT(scheduleRefresh()));
        // Also catch mount directories that do not exist yet and a UDisks restart.
        connect(&m_poll, &QTimer::timeout, this, &Drives::refresh);
        m_poll.start(5000);
    }
    refresh();
}

// /run/media/<user> appears with the first mount and goes with the last, so
// watch /run/media too and re-arm every time.
void Drives::watch() {
    const auto paths = m_watcher.directories();
    if (!paths.isEmpty())
        m_watcher.removePaths(paths);
    for (const auto &path : {m_media, m_directory})
        if (QFileInfo(path).isDir())
            m_watcher.addPath(path);
}

QVariantList Drives::scan(const QString &directory, bool requireMount) {
    QVariantList list;
    for (const auto &entry : QDir(directory).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) {
        const QString path = entry.absoluteFilePath();
        const QStorageInfo storage(path);
        if (requireMount && (!storage.isValid() || !storage.isReady() || storage.rootPath() != path))
            continue;
        list << QVariantMap{{"name", entry.fileName()},
                            {"path", path},
                            {"device", QString::fromUtf8(storage.device())}, {"mounted", true},
                            {"size", storage.rootPath() == path ? sizeLabel(storage.bytesTotal()) : QString()}};
    }
    return list;
}

QString Drives::sizeLabel(qint64 bytes, const QLocale &locale) {
    if (bytes <= 0)
        return {};
    // Powers of 1000, as on the box: a 32 GB stick says 32 GB, not 29.8 GiB.
    // From 10 up the decimal is dropped: it only adds noise from the sofa.
    double scaled = double(bytes);
    while (scaled >= 1000)
        scaled /= 1000;
    const int decimals = scaled < 10 ? 1 : 0;
    return locale.formattedDataSize(bytes, decimals, QLocale::DataSizeSIFormat);
}

QString Drives::parentDevice(const QString &device) {
    static const QRegularExpression numbered(R"(^(/dev/(?:nvme\d+n\d+|mmcblk\d+))p\d+$)");
    static const QRegularExpression plain(R"(^(/dev/[a-z]+)\d+$)");
    auto match = numbered.match(device);
    if (match.hasMatch())
        return match.captured(1);
    match = plain.match(device);
    return match.hasMatch() ? match.captured(1) : device;
}

void Drives::scheduleRefresh() {
    m_debounce.start();
}

void Drives::refresh() {
    watch();
    publish(m_discovered);
    if (!m_systemDrives || m_queryPending)
        return;
    m_queryPending = true;
    auto bus = QDBusConnection::systemBus();
    const auto message = QDBusMessage::createMethodCall(service, objectRoot, "org.freedesktop.DBus.ObjectManager", "GetManagedObjects");
    auto *query = new QDBusPendingCallWatcher(bus.asyncCall(message, 2000), this);
    connect(query, &QDBusPendingCallWatcher::finished, this, [this, query] {
        const QDBusPendingReply<DiskObjects> reply = *query;
        query->deleteLater();
        m_queryPending = false;
        m_discovered = reply.isValid() ? removableVolumes(reply.value()) : QVariantList();
        publish(m_discovered);
    });
}

void Drives::publish(const QVariantList &discovered) {
    QVariantList list = scan(m_directory, m_systemDrives);
    QSet<QString> mountedDevices;
    for (const auto &drive : list)
        mountedDevices.insert(drive.toMap().value("device").toString());
    for (const auto &drive : discovered) {
        const auto entry = drive.toMap();
        if (!entry.value("mounted").toBool() && !mountedDevices.contains(entry.value("device").toString()))
            list << drive;
    }
    if (list == m_list)
        return;
    QStringList before;
    for (const auto &drive : m_list)
        before << drive.toMap().value("device").toString();
    m_list = list;
    emit changed();
    for (const auto &drive : list) {
        const auto entry = drive.toMap();
        if (!before.contains(entry.value("device").toString()))
            emit added(entry.value("name").toString());
    }
}

void Drives::mount(const QString &device) {
    if (m_actionPending)
        return;
    for (const auto &drive : m_discovered) {
        const auto entry = drive.toMap();
        if (entry.value("device").toString() != device || entry.value("mounted").toBool())
            continue;
        m_actionPending = true;
        const QString name = entry.value("name").toString();
        diskCommand(this, {"mount", "-b", device}, [this, name, device](bool ok) {
            m_actionPending = false;
            refresh();
            if (!ok) {
                emit mountFailed(name);
                return;
            }
            for (const auto &storage : QStorageInfo::mountedVolumes()) {
                const QString mountedDevice = QString::fromUtf8(storage.device());
                if (mountedDevice == device || QFileInfo(mountedDevice).canonicalFilePath() == device) {
                    emit mounted(name, storage.rootPath());
                    return;
                }
            }
            emit mounted(name, {});
        });
        return;
    }
}

void Drives::eject(const QString &path) {
    if (path.isEmpty() || m_actionPending)
        return;
    for (const auto &drive : m_list) {
        const auto entry = drive.toMap();
        const QString device = entry.value("device").toString();
        if (entry.value("path").toString() != path && device != path)
            continue;
        if (!device.startsWith("/dev/"))
            return;
        const QString name = entry.value("name").toString();
        const QString canonical = QFileInfo(device).canonicalFilePath();
        const QString disk = parentDevice(canonical.isEmpty() ? device : canonical);
        m_actionPending = true;
        auto powerOff = [this, name, disk](bool ok) {
            if (!ok || diskMounted(disk)) {
                m_actionPending = false;
                refresh();
                if (ok)
                    emit unmounted(name);
                else
                    emit ejectFailed(name);
                return;
            }
            diskCommand(this, {"power-off", "-b", disk}, [this, name](bool ok) {
                m_actionPending = false;
                refresh();
                if (ok)
                    emit ejected(name);
                else
                    emit unmounted(name);
            });
        };
        if (entry.value("mounted").toBool())
            diskCommand(this, {"unmount", "-b", device}, powerOff);
        else
            powerOff(true);
        return;
    }
}
