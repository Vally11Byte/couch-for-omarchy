#include "typer.h"

#include <QSet>
#include <csignal>
#include <sys/prctl.h>

void TypingQueue::text(const QString &text) {
    // wtype gives each different character of a call a key code of its own,
    // from 9 up, and Hyprland's bindings see those codes: the 28th would be
    // 36, Return, which Couch's keyboard over an app holds. So one call
    // types at most 27 different characters.
    constexpr int mostKinds = 27;
    for (const char32_t character : text.toUcs4()) {
        const QString one = QString::fromUcs4(&character, 1);
        bool fits = !m_pending.isEmpty() && m_pending.back().first() == "--";
        if (fits && !m_pending.back().last().contains(one)) {
            const auto kinds = m_pending.back().last().toUcs4();
            fits = QSet<char32_t>(kinds.begin(), kinds.end()).size() < mostKinds;
        }
        if (fits)
            m_pending.back().last() += one;
        else
            m_pending.enqueue({"--", one});
    }
}

void TypingQueue::keys(const QStringList &arguments) {
    if (!arguments.isEmpty())
        m_pending.enqueue(arguments);
}

Typer::Typer(QObject *parent) : QObject(parent) {
    // Keys must not keep arriving after Couch is gone.
    m_process.setChildProcessModifier([] { ::prctl(PR_SET_PDEATHSIG, SIGTERM); });
    connect(&m_process, &QProcess::finished, this, &Typer::startNext, Qt::QueuedConnection);
    connect(&m_process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart)
            startNext();
    }, Qt::QueuedConnection);
}

void Typer::text(const QString &text) {
    m_queue.text(text);
    startNext();
}

void Typer::key(const QString &name) {
    m_queue.keys({"-k", name});
    startNext();
}

QStringList Typer::suggestions(const QString &kind, const QString &text, const QString &lan, const QString &country) {
    // The country's own domain, which is not always its code.
    const QString code = country.toLower();
    const QString own = code.size() != 2 || code == "us" ? QString() : code == "gb" ? ".uk" : "." + code;
    if (kind == "local")
        return {lan};
    if (kind == "app") {
        QStringList all{"https://", "www.", ".com"};
        if (!own.isEmpty())
            all << own;
        return all << "@gmail.com" << "@outlook.com" << "@icloud.com";
    }
    if (kind != "address" && kind != "web")
        return {};
    const bool site = kind == "web";
    if (text.isEmpty())
        return site ? QStringList{"https://", "http://", "www."} : QStringList{"http://", "https://", lan, "localhost"};
    if (text.endsWith("://"))
        return site ? QStringList{"www.", lan} : QStringList{lan, "localhost"};
    const QString rest = text.contains("://") ? text.section("://", 1) : text;
    if (rest.contains('/'))
        return {"/"};
    if (site) {
        QStringList ends{".com"};
        if (!own.isEmpty())
            ends << own;
        return ends << ".org" << ".net" << ".tv" << "/";
    }
    // Jellyfin's port, then Kodi's.
    return rest.contains(':') ? QStringList{"/"} : QStringList{":8096", ":8080", ".local", ".com"};
}

void Typer::browserBack() {
    m_queue.keys({"-M", "alt", "-k", "Left", "-m", "alt"});
    startNext();
}

void Typer::startNext() {
    if (!m_queue.empty() && m_process.state() == QProcess::NotRunning)
        m_process.start("wtype", m_queue.take());
}
