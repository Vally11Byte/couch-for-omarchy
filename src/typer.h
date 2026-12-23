#pragma once

#include <QObject>
#include <QProcess>
#include <QQueue>
#include <QStringList>

// What the on-screen keyboard still has to type, in order. Letters waiting
// together go out as one wtype call, so fast typing is not a process per
// key. Kept apart from the process so the tests can check it.
class TypingQueue {
public:
    void text(const QString &text);
    void keys(const QStringList &arguments);
    bool empty() const { return m_pending.isEmpty(); }
    QStringList take() { return m_pending.dequeue(); }
    void clear() { m_pending.clear(); }

private:
    QQueue<QStringList> m_pending;
};

// Types into the app in front through Omarchy's wtype, one call at a time.
// wtype brings its own keymap, so any character arrives as itself whatever
// the keyboard layout. (fcitx5 holds the input-method protocol, so Couch
// cannot be an input method itself.)
class Typer : public QObject {
    Q_OBJECT

public:
    explicit Typer(QObject *parent = nullptr);
    Q_INVOKABLE void text(const QString &text);
    Q_INVOKABLE void key(const QString &name);
    // What is typed often into such a field, given what is there already:
    // `lan` starts this network's addresses, `country` is a code like "IT".
    Q_INVOKABLE static QStringList suggestions(const QString &kind, const QString &text, const QString &lan, const QString &country);
    void browserBack();
    void discardPending() { m_queue.clear(); }

private:
    void startNext();
    TypingQueue m_queue;
    QProcess m_process;
};
