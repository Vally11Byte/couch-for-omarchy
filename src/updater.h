#pragma once

#include <QDateTime>
#include <QNetworkAccessManager>
#include <QObject>
#include <QTimer>
#include <QVariantList>

// Couch's own updates, by release. bin/install builds Couch from a git
// checkout of a release tag and puts it in ~/.local/bin; this asks GitHub now
// and then for the project's releases, and when a newer one is out, on
// request checks out its tag, builds, installs, and restarts. Commits pushed
// between releases never reach anyone. The same list, with each release's
// notes, is what Settings shows under About.
class Updater : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString version READ version CONSTANT)
    Q_PROPERTY(QString commit READ commit CONSTANT)
    Q_PROPERTY(QString repository READ repository CONSTANT)
    Q_PROPERTY(bool available READ available NOTIFY changed)
    Q_PROPERTY(QString latest READ latest NOTIFY changed)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    // "", "loading", "ready", or "failed": the release list from GitHub.
    Q_PROPERTY(QString state READ state NOTIFY changed)
    // Newest first: {version, name, date, notes (Markdown)}.
    Q_PROPERTY(QVariantList releases READ releases NOTIFY changed)
    // A build of no release: what Couch built by hand is.
    Q_PROPERTY(bool dev READ dev CONSTANT)
    // bin/install put this Couch here, so bin/uninstall can take it away.
    Q_PROPERTY(bool removable READ removable CONSTANT)
    // While the Debug section plays an update that never happened: the
    // release it pretends was just installed.
    Q_PROPERTY(QString demoVersion READ demoVersion NOTIFY changed)

public:
    explicit Updater(QObject *parent = nullptr);

    // The release this Couch was built from ("0.2.0"), empty for a build
    // that is not exactly a release tag; the commit and checkout either way.
    // bin/build writes them.
    static QString version();
    static QString commit();
    static QString source();
    static QString repository() { return "Vally11Byte/couch-for-omarchy"; }

    bool available() const;
    QString latest() const;
    bool busy() const { return m_busy; }
    QString state() const { return m_state; }
    QVariantList releases() const { return m_releases; }
    bool dev() const { return version().isEmpty(); }
    static bool removable();
    QString demoVersion() const { return m_demoVersion; }

    // "v1.2.3" → "1.2.3"; anything that is not a plain release tag → "".
    static QString tagVersion(const QString &tag);
    // Negative, zero, or positive as `a` is older, the same, or newer.
    static int compareVersions(const QString &a, const QString &b);
    // GitHub's release list, published releases only, newest first.
    static QVariantList parseReleases(const QByteArray &json);

    Q_INVOKABLE void check();
    // Debug: sample releases in place of GitHub's, as if the newest had just
    // been installed; endDemo() goes back to the real list.
    Q_INVOKABLE void startDemo();
    Q_INVOKABLE void endDemo();
    Q_INVOKABLE void update();
    // The notes of one release, empty while unknown.
    Q_INVOKABLE QString notes(const QString &version) const;
    // After bin/install ran in a terminal: restart when Couch changed.
    void installFinished();

signals:
    void changed();
    void failed(const QString &message);
    // The update needs the password; Backend runs bin/install in a terminal.
    void needsTerminal(const QString &command);

private:
    // Only a release installed by bin/install updates itself; a build run
    // from a checkout, or one between releases, is left alone.
    bool updatable() const;
    static bool installed();
    void restart();

    QNetworkAccessManager m_network;
    QTimer m_timer;
    QDateTime m_started;
    QString m_state;
    QVariantList m_releases;
    QString m_demoVersion;
    bool m_busy = false;
};
