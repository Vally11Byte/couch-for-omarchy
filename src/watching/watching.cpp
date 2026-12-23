#include "watching.h"
#include "items.h"
#include "jellyfin.h"
#include "kodi.h"
#include "../couchconfig.h"
#include "../intents.h"

#include <QTimer>
#include <algorithm>
#include <memory>

Watching::Watching(const QString &path, WatchProvider::Launch launch, QObject *parent)
    : QObject(parent), m_path(path) {
    m_providers.push_back(std::make_unique<Jellyfin>());
    m_providers.push_back(std::make_unique<Kodi>());
    static_cast<Kodi *>(provider("kodi"))->showLocalPlayer = [this] { emit localKodiReady(); };
    for (const auto &entry : m_providers) {
        entry->launch = launch;
        entry->updated = [this] {
            if (m_pending)
                m_refreshAgain = true;
            else
                refresh();
        };
        entry->failure = [this](const QString &message) { emit playbackFailed(message); };
    }
    auto *timer = new QTimer(this);
    connect(timer, &QTimer::timeout, this, &Watching::refresh);
    timer->start(180000);
    reload();
}

WatchProvider *Watching::provider(const QString &id) const {
    for (const auto &entry : m_providers)
        if (entry->id() == id)
            return entry.get();
    return nullptr;
}

void Watching::reload() {
    const auto config = CouchConfig::read(m_path);
    if (config.isEmpty())
        return;
    const auto dismissed = config.value("watchingDismissed").toObject();
    if (m_dismissed != dismissed) {
        m_dismissed = dismissed;
        emit itemsChanged();
    }
    const auto settings = config.value("watching").toObject();
    if (m_settings == settings)
        return;
    m_settings = settings;
    ++m_revision;
    m_pending = 0;
    m_refreshAgain = false;
    m_items.clear();
    m_films.clear();
    m_series.clear();
    m_genres.clear();
    emit genresChanged();
    search({});
    ++m_browse;
    ++m_arranged;
    m_all.clear();
    m_library.clear();
    m_shown.clear();
    m_browsing = 0;
    m_described.reset();
    m_detail.clear();
    emit libraryChanged();
    emit detailChanged();
    m_choosing = false;
    m_offline.clear();
    for (const auto &entry : m_providers)
        entry->configure(settings.value(entry->id()).toObject());
    emit settingsChanged();
    emit itemsChanged();
    refresh();
}

void Watching::refresh() {
    if (m_pending)
        return;
    const auto revision = m_revision;
    for (const auto &entry : m_providers) {
        if (!entry->configured())
            continue;
        if (m_genres.value(entry->id()).isEmpty())
            entry->genres([this, id = entry->id(), revision](const QStringList &names) {
                if (revision != m_revision || names.isEmpty())
                    return;
                m_genres.insert(id, names);
                emit genresChanged();
            });
        ++m_pending;
        const QString id = entry->id();
        entry->refresh([this, id, revision](WatchProvider::Shelves shelves) {
            if (revision != m_revision)
                return;
            --m_pending;
            if (shelves.films)
                m_films.insert(id, std::move(*shelves.films));
            if (shelves.series)
                m_series.insert(id, std::move(*shelves.series));
            if (shelves.watching) {
                m_items.insert(id, std::move(*shelves.watching));
                m_offline.removeAll(id);
            } else if (!m_offline.contains(id)) {
                m_offline << id;
            }
            emit itemsChanged();
            if (!m_pending && m_refreshAgain) {
                m_refreshAgain = false;
                QTimer::singleShot(0, this, &Watching::refresh);
            }
        });
    }
}

namespace {
QVariantList tiles(const WatchProvider::Items &items, const QString &kind) {
    QVariantList result;
    for (const auto &item : items)
        result.append(QVariantMap{{"kind", kind}, {"provider", item.provider}, {"id", item.id},
                                  {"name", item.title}, {"title", item.title}, {"subtitle", item.subtitle}, {"episode", item.episode}, {"position", item.position},
                                  {"duration", item.duration}, {"art", item.art.toString()}, {"lastPlayed", item.lastPlayed},
                                  {"watched", item.watched}, {"series", item.type == WatchItem::Series}});
    return result;
}
}

void Watching::browse(bool series) {
    const auto browse = ++m_browse;
    m_all.clear();
    m_genre.clear();
    m_byName = false;
    m_browsing = 0;
    for (const auto &entry : m_providers) {
        if (!entry->configured())
            continue;
        ++m_browsing;
        entry->library(series, [this, browse](const std::optional<WatchProvider::Items> &items) {
            if (browse != m_browse)
                return;
            --m_browsing;
            // Nothing from this one, perhaps after a long wait: what is on
            // the screen stays as it is.
            if (!items || items->isEmpty()) {
                emit libraryChanged();
                return;
            }
            m_all += *items;
            m_libraryGenres.clear();
            for (const auto &item : std::as_const(m_all))
                for (const auto &genre : item.genres)
                    if (!m_libraryGenres.contains(genre, Qt::CaseInsensitive))
                        m_libraryGenres << genre;
            m_libraryGenres.sort(Qt::CaseInsensitive);
            arrange(m_genre, m_byName);
        });
    }
    m_libraryGenres.clear();
    arrange({}, false);
}

void Watching::arrange(const QString &genre, bool byName) {
    m_genre = genre;
    m_byName = byName;
    ++m_arranged;
    m_fetching = false;
    m_library = WatchItems::arranged(m_all, byName, genre);
    m_shown.clear();
    emit libraryChanged();
    browseMore();
}

void Watching::browseMore() {
    constexpr int step = 60;
    const auto from = m_shown.size();
    if (m_fetching || from >= m_library.size())
        return;
    m_fetching = true;
    // Each server gives the pictures of its own.
    struct More { WatchProvider::Items items; int pending = 0; };
    const auto more = std::make_shared<More>();
    more->items = m_library.mid(from, step);
    QList<WatchProvider *> servers;
    for (const auto &entry : m_providers)
        if (std::any_of(more->items.cbegin(), more->items.cend(), [&](const WatchItem &item) { return item.provider == entry->id(); }))
            servers << entry.get();
    more->pending = int(servers.size());
    for (auto *entry : std::as_const(servers)) {
        WatchProvider::Items own = more->items;
        own.removeIf([&](const WatchItem &item) { return item.provider != entry->id(); });
        entry->artwork(own, [this, more, id = entry->id(), arranged = m_arranged](const WatchProvider::Items &pictured) {
            qsizetype at = 0;
            for (auto &item : more->items)
                if (item.provider == id)
                    item.art = pictured.at(at++).art;
            if (--more->pending || arranged != m_arranged)
                return;
            m_fetching = false;
            m_shown += tiles(more->items, "library");
            emit libraryChanged();
        });
    }
}

std::optional<WatchItem> Watching::known(const QString &providerId, const QString &itemId) const {
    for (const auto &list : {m_films.value(providerId), m_series.value(providerId), m_found.value(providerId), m_all, m_episodes, m_items.value(providerId)})
        for (const auto &item : list)
            if (item.id == itemId && item.provider == providerId)
                return item;
    if (m_described && m_described->id == itemId && m_described->provider == providerId)
        return m_described;
    return {};
}

void Watching::describe(const QString &providerId, const QString &itemId) {
    const auto item = known(providerId, itemId);
    auto *entry = provider(providerId);
    if (!item || !entry)
        return;
    const bool again = m_described && m_described->id == itemId && m_described->provider == providerId;
    m_described = item;
    if (!again) {
        m_details = {};
        m_episodes.clear();
    }
    m_loading = !again && item->type == WatchItem::Series;
    showDetail();
    const auto current = [this, itemId, providerId] { return m_described && m_described->id == itemId && m_described->provider == providerId; };
    entry->artwork({*item}, [this, current](const WatchProvider::Items &pictured) {
        if (!current())
            return;
        m_described->art = pictured.first().art;
        showDetail();
    });
    entry->details(*item, [this, current](const WatchDetails &details) {
        if (!current())
            return;
        m_details = details;
        if (details.position && m_described->type == WatchItem::Film)
            remember(m_described->provider, m_described->id, details.watched, *details.position);
        else
            showDetail();
    });
    if (item->type != WatchItem::Series)
        return;
    entry->episodes(*item, [this, entry, current](const std::optional<WatchProvider::Items> &episodes) {
        entry->artwork(WatchItems::inOrder(episodes.value_or(WatchProvider::Items())), [this, current](const WatchProvider::Items &pictured) {
            if (!current())
                return;
            m_loading = false;
            m_episodes = pictured;
            showDetail();
        });
    });
}

void Watching::showDetail() {
    if (!m_described)
        return;
    m_detail = tiles({*m_described}, "library").first().toMap();
    m_detail.insert({{"plot", m_details.plot}, {"rating", m_details.rating}, {"backdrop", m_details.backdrop.toString()},
                     {"year", m_described->year}, {"genres", m_described->genres}, {"loading", m_loading}});
    QVariantList episodes;
    for (const auto &item : std::as_const(m_episodes)) {
        auto one = tiles({item}, "episode").first().toMap();
        one.insert({{"season", item.season}, {"number", item.number}, {"label", item.name}});
        episodes << one;
    }
    m_detail.insert("episodes", episodes);
    if (const auto next = WatchItems::nextEpisode(m_episodes))
        m_detail.insert("next", next->id);
    emit detailChanged();
}

// Every list that has it says the same.
void Watching::remember(const QString &providerId, const QString &itemId, bool watched, double position) {
    bool changed = false;
    const auto mark = [&](WatchItem &one) {
        if (one.id != itemId || one.provider != providerId)
            return;
        changed |= one.watched != watched || one.position != position;
        one.watched = watched;
        one.position = position;
    };
    for (auto *list : {&m_films[providerId], &m_found[providerId], &m_all, &m_library, &m_episodes})
        for (auto &one : *list)
            mark(one);
    if (m_described)
        mark(*m_described);
    for (auto &shown : m_shown) {
        auto one = shown.toMap();
        if (one.value("id") != itemId || one.value("provider") != providerId)
            continue;
        one.insert("watched", watched);
        one.insert("position", position);
        shown = one;
    }
    showDetail();
    if (!changed)
        return;
    emit libraryChanged();
    emit foundChanged();
}

void Watching::setWatched(const QString &providerId, const QString &itemId, bool watched) {
    const auto item = known(providerId, itemId);
    auto *entry = provider(providerId);
    if (!item || !entry || item->type == WatchItem::Series)
        return;
    entry->setWatched(*item, watched, [this, providerId, itemId, watched, entry](bool done) {
        if (!done) {
            emit playbackFailed(tr("%1 not answering").arg(entry->name()));
            return;
        }
        remember(providerId, itemId, watched, 0);
        refresh();
    });
}

QString Watching::playing(const QString &key) const { return Jellyfin::playing(key); }
bool Watching::kodiInstalled() const { return Kodi::installed(); }

QVariantList Watching::films() const { return tiles(WatchItems::newest({m_films.value("jellyfin"), m_films.value("kodi")}), "library"); }
QVariantList Watching::series() const { return tiles(WatchItems::newest({m_series.value("jellyfin"), m_series.value("kodi")}), "library"); }

QVariantList Watching::found() const { return tiles(m_found.value("jellyfin") + m_found.value("kodi"), "library"); }

QStringList Watching::genres() const {
    QStringList all;
    for (const auto &list : m_genres)
        for (const auto &name : list)
            if (!name.isEmpty() && !all.contains(name, Qt::CaseInsensitive))
                all << name;
    all.sort(Qt::CaseInsensitive);
    return all;
}

QString Watching::genreIn(const QStringList &genres, const QString &words) {
    const QString wanted = Intents::folded(words);
    QString begun;
    for (const auto &name : genres) {
        const QString genre = Intents::folded(name);
        if (genre == wanted)
            return name;
        // Half typed, it is already on its way.
        if (begun.isEmpty() && wanted.size() >= 3 && genre.startsWith(wanted))
            begun = name;
    }
    return begun;
}

void Watching::search(const QString &words) {
    const auto search = ++m_search;
    m_searching = 0;
    m_found.clear();
    const QString wanted = words.simplified();
    if (!wanted.isEmpty()) {
        for (const auto &entry : m_providers) {
            if (!entry->configured())
                continue;
            const auto ask = [&](const QString &text, WatchProvider::By by) {
                ++m_searching;
                entry->search(text, by, [this, search, id = entry->id()](const std::optional<WatchProvider::Items> &items) {
                    if (search != m_search)
                        return;
                    --m_searching;
                    auto &found = m_found[id];
                    for (const auto &item : items.value_or(WatchProvider::Items()))
                        if (std::none_of(found.cbegin(), found.cend(), [&](const WatchItem &one) { return one.id == item.id; }))
                            found << item;
                    emit foundChanged();
                });
            };
            ask(wanted, WatchProvider::Name);
            if (const QString genre = genreIn(m_genres.value(entry->id()), wanted); !genre.isEmpty())
                ask(genre, WatchProvider::Genre);
        }
    }
    emit foundChanged();
}

QVariantList Watching::items() const {
    WatchProvider::Items combined;
    for (const auto &entry : m_providers)
        combined += m_items.value(entry->id());
    return tiles(WatchItems::sorted(WatchItems::visible(combined, m_dismissed)), "watching");
}

void Watching::setMpvInput(std::function<QStringList()> input) {
    static_cast<Jellyfin *>(provider("jellyfin"))->mpvInput = std::move(input);
}

void Watching::dismiss(const QString &id, const QString &itemId) {
    for (const auto &item : m_items.value(id)) {
        if (item.id != itemId)
            continue;
        auto config = CouchConfig::read(m_path);
        if (!config.isEmpty()) {
            auto dismissed = config.value("watchingDismissed").toObject();
            auto positions = dismissed.value(id).toObject();
            positions.insert(itemId, item.position);
            dismissed.insert(id, positions);
            config.insert("watchingDismissed", dismissed);
            if (CouchConfig::write(m_path, config)) {
                reload();
                return;
            }
        }
        emit playbackFailed(tr("Could not save watching settings"));
        return;
    }
}

void Watching::play(const QString &id, const QString &itemId) { play(id, itemId, false); }
void Watching::playFromStart(const QString &id, const QString &itemId) { play(id, itemId, true); }

void Watching::play(const QString &id, const QString &itemId, bool fromStart) {
    auto item = known(id, itemId);
    if (!item)
        return;
    if (fromStart) {
        item->fromStart = true;
        item->position = 0;
    }
    start(*item);
}

void Watching::kodiMedia(const QString &method, std::function<void(bool)> done) {
    static_cast<Kodi *>(provider("kodi"))->media(method, std::move(done));
}

void Watching::watch(const QString &spoken, std::function<void(const QString &, const QList<Offer> &)> done) {
    const auto wanted = Intents::title(spoken);
    if (wanted.name.isEmpty() || (!jellyfinEnabled() && !kodiEnabled()))
        return done({}, {});
    // The servers look for the words as they are; the longest one alone also
    // finds a title that was heard or is written a little differently.
    QStringList queries{wanted.name};
    const auto words = wanted.name.split(' ');
    const QString longest = *std::max_element(words.cbegin(), words.cend(), [](const auto &a, const auto &b) { return a.size() < b.size(); });
    if (words.size() > 1 && longest.size() >= 4)
        queries << longest;
    // As it was said too: folded, some scripts are no longer the words.
    if (!wanted.said.isEmpty() && wanted.said.toCaseFolded() != wanted.name)
        queries << wanted.said;
    struct Search { int pending = 0; WatchProvider::Items items; };
    const auto search = std::make_shared<Search>();
    // What was left halfway comes first: it goes on from there.
    for (const auto &entry : m_providers)
        search->items += m_items.value(entry->id());
    for (const auto &entry : m_providers) {
        search->items += m_films.value(entry->id()) + m_series.value(entry->id());
        search->pending += entry->configured() ? queries.size() : 0;
    }
    for (const auto &entry : m_providers) {
        if (!entry->configured())
            continue;
        for (const auto &query : std::as_const(queries)) {
            entry->search(query, WatchProvider::Name, [this, search, wanted, done, revision = m_revision](const std::optional<WatchProvider::Items> &items) {
                search->items += items.value_or(WatchProvider::Items());
                if (--search->pending || revision != m_revision)
                    return;
                WatchProvider::Items matching;
                for (const auto &item : std::as_const(search->items))
                    if (wanted.kind == Intents::Title::Any || (wanted.kind == Intents::Title::Film) == (item.type == WatchItem::Film))
                        matching << item;
                const WatchProvider::Items candidates = WatchItems::distinct(matching);
                QStringList titles;
                for (const auto &item : candidates)
                    titles << item.title;
                const auto match = Intents::matchTitle(wanted.name, titles);
                // Not said to be a film, it has to be plainly this title.
                if (match.index < 0 || match.confidence < (wanted.library ? 0.72 : 0.85))
                    return done({}, {});
                const QList<int> choices = Intents::titleChoices(wanted.name, titles);
                if (choices.size() <= 1) {
                    const WatchItem item = candidates.at(choices.value(0, match.index));
                    start(item);
                    return done(item.title, {});
                }
                offer(candidates, choices, done);
            });
        }
    }
}

// The films and series a name may mean, with their pictures, which some
// servers give only when asked.
void Watching::offer(const WatchProvider::Items &candidates, const QList<int> &choices,
                     std::function<void(const QString &, const QList<Offer> &)> done) {
    struct Pictured { int pending = 0; WatchProvider::Items items; };
    const auto pictured = std::make_shared<Pictured>();
    for (const int index : choices)
        pictured->items << candidates.at(index);
    QStringList providers;
    for (const auto &item : std::as_const(pictured->items))
        if (!providers.contains(item.provider))
            providers << item.provider;
    pictured->pending = int(providers.size());
    for (const auto &id : std::as_const(providers)) {
        WatchProvider::Items own;
        for (const auto &item : std::as_const(pictured->items))
            if (item.provider == id)
                own << item;
        provider(id)->artwork(own, [this, pictured, done, revision = m_revision](const WatchProvider::Items &with) {
            for (auto &item : pictured->items)
                for (const auto &other : with)
                    if (other.provider == item.provider && other.id == item.id)
                        item.art = other.art;
            if (--pictured->pending || revision != m_revision)
                return;
            QList<Offer> offers;
            for (const auto &item : std::as_const(pictured->items)) {
                Offer offer;
                offer.name = item.title;
                if (item.type == WatchItem::Film && item.year)
                    offer.text = QString::number(item.year);
                offer.image = item.art.toString();
                offer.pick = [this, item] {
                    start(item);
                    return tr("Opening %1").arg(item.title);
                };
                offers << offer;
            }
            done({}, offers);
        });
    }
}

void Watching::start(const WatchItem &item) {
    auto *entry = provider(item.provider);
    if (!entry)
        return;
    if (item.type != WatchItem::Series) {
        entry->play(item);
        return;
    }
    if (m_choosing)
        return;
    m_choosing = true;
    entry->episodes(item, [this, entry, revision = m_revision](const std::optional<WatchProvider::Items> &episodes) {
        if (revision != m_revision)
            return;
        m_choosing = false;
        if (const auto next = WatchItems::nextEpisode(episodes.value_or(WatchProvider::Items())))
            entry->play(*next);
        else
            emit playbackFailed(tr("Could not find an episode to play"));
    });
}

QString Watching::jellyfinUrl() const { return m_settings.value("jellyfin").toObject().value("url").toString(); }
QString Watching::kodiUrl() const { return m_settings.value("kodi").toObject().value("url").toString(Kodi::defaultAddress()); }
QString Watching::kodiUser() const { return m_settings.value("kodi").toObject().value("username").toString(); }
bool Watching::jellyfinEnabled() const { return provider("jellyfin")->configured(); }
bool Watching::kodiEnabled() const { return provider("kodi")->configured(); }

void Watching::setStatus(const QString &status, bool busy) {
    m_status = status;
    m_busy = busy;
    emit statusChanged();
}

bool Watching::save(const QString &id, const QJsonObject &settings) {
    auto config = CouchConfig::read(m_path);
    if (config.isEmpty())
        return false;
    auto watching = config.value("watching").toObject();
    if (settings.isEmpty())
        watching.remove(id);
    else
        watching.insert(id, settings);
    config.insert("watching", watching);
    if (!CouchConfig::write(m_path, config))
        return false;
    reload();
    return true;
}

void Watching::signIn(const QString &url, const QString &user, const QString &password) {
    if (m_busy)
        return;
    setStatus(tr("Signing in…"), true);
    static_cast<Jellyfin *>(provider("jellyfin"))->signIn(url, user, password, [this](const QJsonObject &config, const QString &error) {
        if (!error.isEmpty())
            setStatus(error);
        else
            setStatus(save("jellyfin", config) ? tr("Signed in to Jellyfin") : tr("Could not save watching settings"));
    });
}

void Watching::signOut() {
    if (!m_busy)
        setStatus(save("jellyfin", {}) ? tr("Signed out of Jellyfin") : tr("Could not save watching settings"));
}

void Watching::saveKodi(const QString &url, const QString &user, const QString &password, bool enabled) {
    const QString address = url.trimmed().isEmpty() ? Kodi::defaultAddress() : url.trimmed();
    if (!Tiles::validUrl(address) || !QUrl(address).userInfo().isEmpty()) {
        setStatus(tr("Enter a valid HTTP or HTTPS address"));
        return;
    }
    auto settings = m_settings.value("kodi").toObject();
    if (user.isEmpty() || !password.isEmpty() || user != kodiUser())
        settings.insert("password", password);
    settings.insert("url", address);
    settings.insert("username", user);
    settings.insert("enabled", enabled);
    if (!save("kodi", settings)) {
        setStatus(tr("Could not save watching settings"));
    } else if (!enabled) {
        setStatus(tr("Kodi settings saved"));
    } else {
        setStatus(tr("Checking Kodi…"), true);
        static_cast<Kodi *>(provider("kodi"))->check([this](const QString &error) {
            setStatus(error.isEmpty() ? tr("Kodi settings saved") : error);
        });
    }
}
