#pragma once

#include <QDBusUnixFileDescriptor>
#include <QObject>
#include <QString>

// Couch's place in the login session: starting with it (a systemd user
// service), and hearing from logind when the machine goes to sleep and
// wakes up again.
class Session : public QObject {
    Q_OBJECT
    // Couch starts by itself when the user logs in.
    Q_PROPERTY(bool autostart READ autostart NOTIFY autostartChanged)
    // systemctl is still working on a change.
    Q_PROPERTY(bool busy READ busy NOTIFY autostartChanged)

public:
    explicit Session(const QString &unitDirectory = {}, QObject *parent = nullptr);

    bool autostart() const;
    bool busy() const { return m_busy; }
    Q_INVOKABLE void setAutostart(bool on);
    // Asks logind to hold sleep back a moment, so whoever hears
    // sleeping(true) (the TV being turned off) has time to finish.
    void setHoldSleep(bool hold);

    // The service file, starting `program`. Pure, for the tests.
    static QString unitText(const QString &program);
    // The program the service should start: the installed `couch` when
    // there is one, so a build run once from a checkout does not take over.
    static QString program();

signals:
    void autostartChanged();
    void operationFailed(const QString &message);
    // logind's PrepareForSleep: true right before sleeping, false on waking.
    void sleeping(bool before);

private slots:
    void prepareForSleep(bool before);

private:
    QString unitPath() const;
    QString wantsPath() const;
    bool writeUnit();
    void systemctl(const QStringList &steps);

    void takeSleepLock();

    QString m_unitDirectory;
    bool m_busy = false, m_holdSleep = false;
    QDBusUnixFileDescriptor m_sleepLock;
};
