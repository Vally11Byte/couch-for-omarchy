#pragma once

#include <QByteArray>
#include <QList>
#include <QLocalServer>
#include <QLocalSocket>
#include <QObject>
#include <QPointer>
#include <QProcess>
#include <QTimer>

// Installs and downloads, run in the background one at a time with no terminal
// to look at: Couch shows how far they are. With no terminal, sudo asks a
// program for the password (SUDO_ASKPASS): that program is Couch itself, which
// passes the question on to the Couch on screen, over a socket.
class Jobs : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool running READ running NOTIFY changed)
    // What it is doing, in the user's language.
    Q_PROPERTY(QString name READ name NOTIFY changed)
    // 0 to 100, or -1 when it does not say.
    Q_PROPERTY(int percent READ percent NOTIFY changed)
    Q_PROPERTY(bool asking READ asking NOTIFY askingChanged)
    // The last password was not the right one.
    Q_PROPERTY(bool wrong READ wrong NOTIFY askingChanged)

public:
    explicit Jobs(QObject *parent = nullptr);
    ~Jobs() override;

    // `script` is for bash; `task` names it in finished().
    void run(const QString &task, const QString &name, const QByteArray &script);
    bool running() const { return m_process != nullptr; }
    QString name() const { return m_current.name; }
    int percent() const { return m_percent; }
    bool asking() const { return m_question != nullptr; }
    bool wrong() const { return m_wrong; }

    Q_INVOKABLE void answer(const QString &password);
    // No password: the job ends there.
    Q_INVOKABLE void cancel();

    // The other end, in the process sudo starts: prints the password.
    static int askPass(const QString &socket);
    // Set for a job, and only there: where to ask.
    static constexpr const char *socketVariable = "COUCH_ASKPASS";
    // The program sudo runs to ask; the tests use one of their own.
    void setAskProgram(const QString &program) { m_askProgram = program; }

    // How far the last line of a job's output says it is.
    static int percentIn(const QByteArray &output);
    // The sudo a question comes from: the parent of `asker`, when it is a sudo
    // that descends from `job`. 0 for anything else, which gets no answer.
    static int sudoAsking(const QString &proc, int asker, int job);

signals:
    void changed();
    void askingChanged();
    void finished(const QString &task, const QString &name, bool success, bool cancelled);

private:
    struct Job { QString task, name; QByteArray script; };
    void next();
    void question();
    void reply(QLocalSocket *socket);
    void readProgress();
    void forget();
    void ended(bool success);

    QList<Job> m_queue;
    Job m_current;
    QProcess *m_process = nullptr;
    QLocalServer m_server;
    QPointer<QLocalSocket> m_question;
    QTimer m_progress;
    QString m_askProgram, m_folder;
    // Kept only until the job ends: one install may call sudo several times.
    QByteArray m_password;
    int m_percent = -1, m_askingSudo = 0, m_answeredSudo = 0;
    bool m_wrong = false, m_cancelled = false;
};
