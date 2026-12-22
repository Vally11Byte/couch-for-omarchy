#include "session.h"

#include <QCoreApplication>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QTimer>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QSaveFile>

namespace {
const char *serviceName = "couch.service";
}

Session::Session(const QString &unitDirectory, QObject *parent)
    : QObject(parent),
      m_unitDirectory(unitDirectory.isEmpty()
                          ? qEnvironmentVariable("XDG_CONFIG_HOME", QDir::homePath() + "/.config") + "/systemd/user"
                          : unitDirectory) {
    // A service written by another Couch (a checkout, before installing)
    // follows the program that runs now.
    if (unitDirectory.isEmpty() && autostart()) {
        QFile unit(unitPath());
        if (unit.open(QIODevice::ReadOnly) && QString::fromUtf8(unit.readAll()) != unitText(program())) {
            unit.close();
            QTimer::singleShot(0, this, [this] {
                if (writeUnit())
                    systemctl({"daemon-reload"});
                else
                    emit operationFailed(tr("Could not save the Couch autostart service"));
            });
        }
    }
    if (unitDirectory.isEmpty())
        QDBusConnection::systemBus().connect("org.freedesktop.login1", "/org/freedesktop/login1",
                                             "org.freedesktop.login1.Manager", "PrepareForSleep", this,
                                             SLOT(prepareForSleep(bool)));
}

QString Session::unitPath() const {
    return m_unitDirectory + "/" + serviceName;
}

// `systemctl --user enable` links the service here; the link is what makes
// it start, so it is what tells whether autostart is on.
QString Session::wantsPath() const {
    return m_unitDirectory + "/graphical-session.target.wants/" + serviceName;
}

bool Session::autostart() const {
    return QFileInfo::exists(wantsPath()) && QFileInfo::exists(unitPath());
}

QString Session::program() {
    // bin/install puts Couch here; /usr/bin is where its old package did.
    for (const QString &path : {QDir::homePath() + "/.local/bin/couch", QString("/usr/bin/couch")})
        if (QFileInfo(path).isExecutable())
            return path;
    return QCoreApplication::applicationFilePath();
}

QString Session::unitText(const QString &program) {
    // graphical-session.target is reached once Hyprland runs (Omarchy
    // starts it at login), so the TV has a compositor to open on.
    // Restarted only after a crash: Quit means quit.
    return QString("[Unit]\n"
                   "Description=Couch, the TV home screen for Omarchy\n"
                   "PartOf=graphical-session.target\n"
                   "After=graphical-session.target\n"
                   "\n"
                   "[Service]\n"
                   "ExecStart=\"%1\"\n"
                   "Restart=on-failure\n"
                   "RestartSec=2\n"
                   "\n"
                   "[Install]\n"
                   "WantedBy=graphical-session.target\n")
        .arg(program);
}

bool Session::writeUnit() {
    QDir().mkpath(m_unitDirectory);
    QSaveFile file(unitPath());
    const auto data = unitText(program()).toUtf8();
    return file.open(QIODevice::WriteOnly) && file.write(data) == data.size() && file.commit();
}

void Session::setAutostart(bool on) {
    if (on == autostart() || m_busy)
        return;
    if (on) {
        if (!writeUnit()) {
            emit operationFailed(tr("Could not save the Couch autostart service"));
            emit autostartChanged();
            return;
        }
        systemctl({"daemon-reload", "enable"});
    } else {
        systemctl({"disable"});
    }
}

// Runs the steps one after the other, without waiting on the UI thread.
void Session::systemctl(const QStringList &steps) {
    if (steps.isEmpty()) {
        m_busy = false;
        emit autostartChanged();
        return;
    }
    m_busy = true;
    emit autostartChanged();
    const QString step = steps.first();
    QStringList arguments{"--user", step};
    if (step != "daemon-reload")
        arguments << serviceName;
    auto *process = new QProcess(this);
    auto complete = [this, process, steps](bool success) {
        process->deleteLater();
        if (success) {
            systemctl(steps.mid(1));
        } else {
            m_busy = false;
            emit autostartChanged();
            emit operationFailed(tr("Could not update Couch autostart"));
        }
    };
    connect(process, &QProcess::finished, this, [complete](int code, QProcess::ExitStatus status) {
        complete(code == 0 && status == QProcess::NormalExit);
    });
    connect(process, &QProcess::errorOccurred, this, [complete](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart)
            complete(false);
    });
    QTimer::singleShot(5000, process, [process] { process->kill(); });
    process->start("systemctl", arguments);
}

void Session::prepareForSleep(bool before) {
    emit sleeping(before);
    if (before) {
        // Long enough for a CEC standby or a network request to leave;
        // logind waits at most its InhibitDelayMaxSec anyway.
        QTimer::singleShot(3000, this, [this] { m_sleepLock = QDBusUnixFileDescriptor(); });
    } else {
        takeSleepLock();
    }
}

void Session::setHoldSleep(bool hold) {
    m_holdSleep = hold;
    if (hold)
        takeSleepLock();
    else
        m_sleepLock = QDBusUnixFileDescriptor();
}

void Session::takeSleepLock() {
    if (!m_holdSleep || m_sleepLock.isValid())
        return;
    QDBusMessage call = QDBusMessage::createMethodCall("org.freedesktop.login1", "/org/freedesktop/login1",
                                                       "org.freedesktop.login1.Manager", "Inhibit");
    call << "sleep" << "Couch" << tr("Turning the TV off") << "delay";
    auto *watcher = new QDBusPendingCallWatcher(QDBusConnection::systemBus().asyncCall(call), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, watcher] {
        watcher->deleteLater();
        QDBusPendingReply<QDBusUnixFileDescriptor> reply = *watcher;
        if (reply.isValid() && m_holdSleep)
            m_sleepLock = reply.value();
    });
}
