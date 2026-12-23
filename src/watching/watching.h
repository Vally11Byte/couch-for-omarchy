#pragma once

#include "provider.h"
#include "../intents.h"

#include <QHash>
#include <QVariantList>
#include <memory>
#include <vector>

class Watching : public QObject {
    Q_OBJECT
    Q_PROPERTY(QStringList offlineProviders READ offlineProviders NOTIFY itemsChanged)
    Q_PROPERTY(QVariantList items READ items NOTIFY itemsChanged)
    // The newest films and series of the servers.
    Q_PROPERTY(QVariantList films READ films NOTIFY itemsChanged)
    Q_PROPERTY(QVariantList series READ series NOTIFY itemsChanged)
    // What a search finds in the whole libraries.
    Q_PROPERTY(QVariantList found READ found NOTIFY foundChanged)
    // A whole library, for its page: all of one kind, by genre and in order.
    Q_PROPERTY(QVariantList library READ library NOTIFY libraryChanged)
    Q_PROPERTY(int libraryCount READ libraryCount NOTIFY libraryChanged)
    Q_PROPERTY(QStringList libraryGenres READ libraryGenres NOTIFY libraryChanged)
    Q_PROPERTY(bool browsing READ browsing NOTIFY libraryChanged)
    // A film or series, with what its page says; its episodes too.
    Q_PROPERTY(QVariantMap detail READ detail NOTIFY detailChanged)
    // The genres of both libraries, as the servers name them.
    Q_PROPERTY(QStringList genres READ genres NOTIFY genresChanged)
    Q_PROPERTY(bool searching READ searching NOTIFY foundChanged)
    Q_PROPERTY(QString jellyfinUrl READ jellyfinUrl NOTIFY settingsChanged)
    Q_PROPERTY(QString kodiUrl READ kodiUrl NOTIFY settingsChanged)
    Q_PROPERTY(QString kodiUser READ kodiUser NOTIFY settingsChanged)
    Q_PROPERTY(bool kodiEnabled READ kodiEnabled NOTIFY settingsChanged)
    Q_PROPERTY(bool jellyfinEnabled READ jellyfinEnabled NOTIFY settingsChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY statusChanged)
    Q_PROPERTY(QString status READ status NOTIFY statusChanged)
public:
    Watching(const QString &path, WatchProvider::Launch launch, QObject *parent = nullptr);
    QVariantList items() const;
    QVariantList films() const;
    QVariantList series() const;
    QVariantList found() const;
    QStringList genres() const;
    // The genre meant by a word ("horror"), or nothing.
    QString genreNamed(const QString &words) const { return genreIn(genres(), words); }
    static QString genreIn(const QStringList &genres, const QString &words);
    QVariantList library() const { return m_shown; }
    int libraryCount() const { return int(m_library.size()); }
    QStringList libraryGenres() const { return m_libraryGenres; }
    bool browsing() const { return m_browsing > 0; }
    QVariantMap detail() const { return m_detail; }
    bool searching() const { return m_searching > 0; }
    QStringList offlineProviders() const { return m_offline; }
    void setMpvInput(std::function<QStringList()> input);
    QString jellyfinUrl() const;
    QString kodiUrl() const;
    QString kodiUser() const;
    bool kodiEnabled() const;
    bool jellyfinEnabled() const;
    bool busy() const { return m_busy; }
    QString status() const { return m_status; }
    void reload();
    void kodiMedia(const QString &method, std::function<void(bool)> done);
    // Plays a film or series asked for by name, from the whole libraries,
    // and says its title; an empty one when there is none like it.
    void watch(const QString &spoken, std::function<void(const QString &title, const QList<Offer> &choices)> done);

    Q_INVOKABLE void refresh();
    Q_INVOKABLE void search(const QString &words); // nothing clears it
    Q_INVOKABLE void browse(bool series); // asks the servers
    Q_INVOKABLE void arrange(const QString &genre, bool byName);
    Q_INVOKABLE void browseMore(); // the page nears the end of what it shows
    Q_INVOKABLE void describe(const QString &provider, const QString &id);
    Q_INVOKABLE void setWatched(const QString &provider, const QString &id, bool watched);
    Q_INVOKABLE void playFromStart(const QString &provider, const QString &id);
    // What a running app plays from Jellyfin, by its key, or nothing.
    Q_INVOKABLE QString playing(const QString &key) const;
    Q_INVOKABLE bool kodiInstalled() const;
    Q_INVOKABLE void dismiss(const QString &provider, const QString &id);
    Q_INVOKABLE void play(const QString &provider, const QString &id);
    Q_INVOKABLE void signIn(const QString &url, const QString &user, const QString &password);
    Q_INVOKABLE void signOut();
    Q_INVOKABLE void saveKodi(const QString &url, const QString &user, const QString &password, bool enabled);

signals:
    void genresChanged();
    void foundChanged();
    void libraryChanged();
    void detailChanged();
    void itemsChanged();
    void settingsChanged();
    void statusChanged();
    void localKodiReady();
    void playbackFailed(const QString &message);

private:
    WatchProvider *provider(const QString &id) const;
    void offer(const WatchProvider::Items &candidates, const QList<int> &choices,
               std::function<void(const QString &, const QList<Offer> &)> done);
    void start(const WatchItem &item);
    std::optional<WatchItem> known(const QString &provider, const QString &id) const;
    void showDetail();
    void remember(const QString &provider, const QString &id, bool watched, double position);
    void play(const QString &provider, const QString &id, bool fromStart);
    bool save(const QString &id, const QJsonObject &settings);
    void setStatus(const QString &status, bool busy = false);
    QString m_path;
    QJsonObject m_settings, m_dismissed;
    QStringList m_offline;
    std::vector<std::unique_ptr<WatchProvider>> m_providers;
    QHash<QString, WatchProvider::Items> m_items, m_films, m_series, m_found;
    QHash<QString, QStringList> m_genres;
    WatchProvider::Items m_all, m_library; // all that came, and in the order and genre asked
    QVariantList m_shown;                  // the first of them, with their pictures
    QStringList m_libraryGenres;
    QString m_genre;
    bool m_byName = false;
    bool m_fetching = false; // pictures for more of them
    unsigned m_browse = 0, m_arranged = 0;
    int m_browsing = 0;
    std::optional<WatchItem> m_described;
    WatchDetails m_details;
    WatchProvider::Items m_episodes;
    bool m_loading = false;
    QVariantMap m_detail;
    unsigned m_search = 0; // the latest one: answers to earlier ones are dropped
    int m_searching = 0;
    bool m_choosing = false; // looking up which episode of a series to play
    unsigned m_revision = 0;
    int m_pending = 0;
    bool m_refreshAgain = false;
    bool m_busy = false;
    QString m_status;
};
