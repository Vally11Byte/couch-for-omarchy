#include "cec.h"

#include <QRegularExpression>
#include <QStandardPaths>

Cec::Cec(QObject *parent) : QObject(parent) {
    m_restart.setSingleShot(true);
    connect(&m_restart, &QTimer::timeout, this, &Cec::start);
    connect(&m_process, &QProcess::readyReadStandardOutput, this, &Cec::onOutput);
    // cec-client ends when the adapter goes away (unplugged, or the USB bus
    // reset by a suspend); start it again, waiting longer after each try.
    connect(&m_process, &QProcess::finished, this, [this] {
        if (m_ready) {
            m_ready = false;
            emit readyChanged();
        }
        if (!m_stopping) {
            m_failures = qMin(m_failures + 1, 6);
            m_restart.start(2000 * (1 << (m_failures - 1)));
        }
    });
}

Cec::~Cec() {
    stop();
}

bool Cec::installed() {
    return !QStandardPaths::findExecutable("cec-client").isEmpty();
}

void Cec::start() {
    if (!installed() || m_process.state() != QProcess::NotRunning)
        return;
    m_stopping = false;
    // -t p: a playback device. -d 17: errors and debug lines, where the
    // remote's key presses are logged. -o: the name the TV shows.
    m_process.start("cec-client", {"-t", "p", "-d", "17", "-o", "Couch"});
}

void Cec::stop() {
    m_stopping = true;
    m_restart.stop();
    if (m_process.state() == QProcess::NotRunning)
        return;
    m_process.write("q\n");
    if (!m_process.waitForFinished(1500))
        m_process.kill();
}

bool Cec::command(const QByteArray &line) {
    return m_process.state() == QProcess::Running && m_process.write(line + "\n") == line.size() + 1;
}

QString Cec::keyFromLine(const QString &line) {
    static const QRegularExpression pressed("key pressed: ([a-z0-9 ()]+?) \\(([0-9a-f]+)\\)");
    const auto match = pressed.match(line);
    if (!match.hasMatch())
        return {};
    // libcec's names for the user control codes Couch has a use for.
    static const QHash<QString, QString> keys{
        {"select", "ok"},        {"up", "up"},          {"down", "down"},       {"left", "left"},
        {"right", "right"},      {"exit", "back"},      {"back", "back"},       {"root menu", "home"},
        {"setup menu", "home"},  {"contents menu", "home"}, {"play", "play"},   {"pause", "pause"},
        {"stop", "stop"},        {"enter", "ok"}};
    return keys.value(match.captured(1));
}

void Cec::onOutput() {
    m_pending += m_process.readAllStandardOutput();
    int end;
    while ((end = m_pending.indexOf('\n')) >= 0) {
        const QString line = QString::fromUtf8(m_pending.left(end));
        m_pending.remove(0, end + 1);
        // "waiting for input" comes once the adapter is open and the bus up.
        if (!m_ready && line.contains("waiting for input")) {
            m_ready = true;
            m_failures = 0;
            emit readyChanged();
            continue;
        }
        const QString key = keyFromLine(line);
        if (!key.isEmpty())
            emit keyPressed(key);
    }
}
