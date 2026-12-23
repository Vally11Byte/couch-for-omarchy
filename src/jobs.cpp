#include "jobs.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QRegularExpression>

#include <cstdio>
#include <sys/socket.h>
#include <unistd.h>

Jobs::Jobs(QObject *parent) : QObject(parent), m_askProgram(QCoreApplication::applicationFilePath()) {
    // A second Couch beside the user's has a folder of its own.
    m_folder = qEnvironmentVariable("COUCH_RUNTIME_DIR", qEnvironmentVariable("XDG_RUNTIME_DIR"));
    if (m_folder.isEmpty())
        m_folder = QDir::tempPath();
    m_server.setSocketOptions(QLocalServer::UserAccessOption);
    connect(&m_server, &QLocalServer::newConnection, this, &Jobs::question);
    m_progress.setInterval(500);
    connect(&m_progress, &QTimer::timeout, this, &Jobs::readProgress);
}

Jobs::~Jobs() {
    forget();
    if (m_process)
        m_process->disconnect(this);
}

void Jobs::forget() {
    m_password.fill('\0');
    m_password.clear();
}

void Jobs::run(const QString &task, const QString &name, const QByteArray &script) {
    m_queue.append({task, name, script});
    if (!m_process)
        next();
}

void Jobs::next() {
    if (m_queue.isEmpty())
        return;
    m_current = m_queue.takeFirst();
    m_percent = -1;
    m_wrong = m_cancelled = false;
    m_askingSudo = m_answeredSudo = 0;
    const QString socket = m_folder + "/couch-password.sock";
    if (!m_server.isListening()) {
        QLocalServer::removeServer(socket);
        m_server.listen(socket);
    }
    m_process = new QProcess(this);
    auto environment = QProcessEnvironment::systemEnvironment();
    environment.insert("SUDO_ASKPASS", m_askProgram);
    environment.insert(socketVariable, socket);
    m_process->setProcessEnvironment(environment);
    m_process->setStandardInputFile(QProcess::nullDevice());
    // A file and not a pipe: if Couch quits, a pacman halfway through still
    // has somewhere to write, and finishes its work.
    m_process->setProcessChannelMode(QProcess::MergedChannels);
    m_process->setStandardOutputFile(m_folder + "/couch-job.log");
    // Away from any terminal Couch was started in, where sudo would ask.
    m_process->setChildProcessModifier([] { ::setsid(); });
    connect(m_process, &QProcess::finished, this, [this](int code, QProcess::ExitStatus status) {
        ended(status == QProcess::NormalExit && code == 0);
    });
    connect(m_process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart)
            ended(false);
    });
    m_progress.start();
    m_process->start("bash", {"-c", QString::fromUtf8(m_current.script)});
    emit changed();
}

void Jobs::ended(bool success) {
    m_process->deleteLater();
    m_process = nullptr;
    m_progress.stop();
    m_server.close();
    forget();
    if (m_question) {
        m_question->abort();
        m_question = nullptr;
        emit askingChanged();
    }
    const Job done = std::exchange(m_current, {});
    const bool cancelled = m_cancelled;
    next();
    emit changed();
    emit finished(done.task, done.name, success, cancelled);
}

void Jobs::readProgress() {
    QFile log(m_folder + "/couch-job.log");
    if (!log.open(QIODevice::ReadOnly))
        return;
    log.seek(qMax<qint64>(0, log.size() - 4096));
    const int percent = percentIn(log.readAll());
    if (percent == m_percent)
        return;
    m_percent = percent;
    emit changed();
}

int Jobs::percentIn(const QByteArray &output) {
    // A progress line is written over itself: the last one counts.
    static const QRegularExpression ends("[\r\n]+"), number(R"((\d{1,3})(?:[.,]\d+)?\s?%)");
    const auto lines = QString::fromUtf8(output).split(ends, Qt::SkipEmptyParts);
    if (lines.isEmpty())
        return -1;
    const auto match = number.match(lines.last());
    return match.hasMatch() ? qMin(100, match.captured(1).toInt()) : -1;
}

int Jobs::sudoAsking(const QString &proc, int asker, int job) {
    // {name, parent}; a name may have spaces and brackets of its own.
    const auto process = [&proc](int pid) {
        QFile file(proc + '/' + QString::number(pid) + "/stat");
        if (!file.open(QIODevice::ReadOnly))
            return std::pair<QByteArray, int>{{}, 0};
        const QByteArray stat = file.readAll();
        const int start = stat.indexOf('('), end = stat.lastIndexOf(')');
        return std::pair<QByteArray, int>{stat.mid(start + 1, end - start - 1), stat.mid(end + 2).split(' ').value(1).toInt()};
    };
    if (asker <= 1 || job <= 1)
        return 0;
    const int sudo = process(asker).second;
    if (process(sudo).first != "sudo")
        return 0;
    for (int pid = sudo, steps = 0; pid > 1 && steps < 64; pid = process(pid).second, ++steps)
        if (pid == job)
            return sudo;
    return 0;
}

void Jobs::question() {
    while (auto *socket = m_server.nextPendingConnection()) {
        connect(socket, &QLocalSocket::disconnected, socket, &QObject::deleteLater);
        struct ucred peer {};
        socklen_t size = sizeof(peer);
        const bool known = getsockopt(int(socket->socketDescriptor()), SOL_SOCKET, SO_PEERCRED, &peer, &size) == 0;
        const int sudo = known && m_process ? sudoAsking("/proc", peer.pid, int(m_process->processId())) : 0;
        if (!sudo || m_cancelled || m_question) {
            socket->disconnectFromServer();
            continue;
        }
        m_askingSudo = sudo;
        // The same sudo asking again did not like the last one; another of the
        // same job gets the password that was already given.
        const bool again = sudo == m_answeredSudo;
        if (!again && !m_password.isEmpty()) {
            reply(socket);
            continue;
        }
        forget();
        m_wrong = again;
        m_question = socket;
        connect(socket, &QLocalSocket::disconnected, this, [this, socket] {
            if (m_question != socket)
                return;
            m_question = nullptr;
            emit askingChanged();
        });
        emit askingChanged();
    }
}

void Jobs::reply(QLocalSocket *socket) {
    m_answeredSudo = m_askingSudo;
    socket->write(m_password);
    socket->flush();
    socket->disconnectFromServer();
}

void Jobs::answer(const QString &password) {
    if (!m_question)
        return;
    m_password = password.toUtf8();
    auto *socket = m_question.data();
    m_question = nullptr;
    reply(socket);
    emit askingChanged();
}

void Jobs::cancel() {
    if (!m_question)
        return;
    m_cancelled = true;
    auto *socket = m_question.data();
    m_question = nullptr;
    socket->disconnectFromServer();
    emit askingChanged();
}

int Jobs::askPass(const QString &path) {
    QLocalSocket socket;
    socket.connectToServer(path);
    if (!socket.waitForConnected(3000))
        return 1;
    // As long as the user takes to type it.
    QByteArray password;
    while (socket.waitForReadyRead(-1))
        password += socket.readAll();
    password += socket.readAll();
    if (password.isEmpty())
        return 1;
    password += '\n';
    fwrite(password.constData(), 1, size_t(password.size()), stdout);
    fflush(stdout);
    return 0;
}
