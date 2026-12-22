#pragma once

#include <QColor>
#include <QHash>
#include <QList>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QUrl>

// The apps installed on the system, as the desktop's launcher sees them:
// desktop entries from the XDG data directories, Flatpaks included, and
// Omarchy's web apps, which are desktop entries too.
struct AppEntry {
    QString id;    // "org.kde.kdenlive.desktop"
    QString name;  // in the user's language when the entry has it
    QString icon;  // an absolute image path, or empty
    bool game = false; // its Categories say Game
};

// A web service ready to add with one press.
struct WebService {
    QString name;
    QString url;
    QString iconSlug; // a name in the dashboard-icons collection, or empty
    QString color;
    QString engine;   // empty, or the browser the service requires
    bool game = false;
};

// A package pacman found, for the + page's Install tab.
struct PackageResult {
    QString name;
    QString repo;
    QString text;
    bool installed = false;
};

// A game installed through Steam, for the Games row.
struct SteamGame {
    QString id;    // the app id, "1091500"
    QString name;
    QString art;   // the portrait capsule from Steam's library cache, or empty
};

class SteamLibrary {
public:
    // Every installed game across Steam's library folders, newest played
    // first, without Proton, runtimes, and other tools.
    static QList<SteamGame> games(const QString &steamRoot = {});
    static QStringList libraryPaths(const QByteArray &libraryFolders);
    static QHash<QString, QString> readManifest(const QByteArray &acf);
};

class DesktopApps {
public:
    static QStringList dataDirectories();
    static QList<AppEntry> list(const QString &language = {}, const QStringList &directories = {});
    static QString find(const QString &id, const QStringList &directories = {});
    // Whether a desktop file asks to be started over D-Bus, by the session
    // bus rather than as a child of whoever launches it.
    static bool busActivated(const QString &path);
    static AppEntry read(const QString &path, const QString &id, const QString &language = {});

    // Resolves an icon name from a desktop entry to an image file, looking in
    // the icon themes' app folders from the largest size down.
    static QString iconPath(const QString &icon, const QStringList &directories = {});

    // The tile color that goes with an icon: its most saturated common hue,
    // dark enough that the logo, usually that same hue, stands out on it.
    static QColor tintFor(const QString &imagePath);

    static QList<WebService> webCatalog();
    // Installing apps the way Omarchy does (omarchy-pkg-install): pacman's
    // own search, its descriptions, and no list of Couch's to keep.
    static bool validPackage(const QString &name);
    // `pacman -Ss` output, the names closest to `words` first.
    static QList<PackageResult> parsePackageSearch(const QByteArray &output, const QString &words);
    // The launcher entries (desktop file ids) in `pacman -Ql` output.
    static QStringList launchersIn(const QByteArray &pacmanFiles);
    // Where a web tile's icon comes from, in the order Omarchy's own web
    // apps use (fetch_site_icon in omarchy-webapp-install), after the
    // Dashboard Icons PNG when the service has one there. "page:<url>"
    // stands for the page itself, read for its apple-touch-icon link.
    static QStringList webIconSources(const QString &url, const QString &slug = {});
    // The apple-touch-icon a page links to, made absolute; empty if none.
    static QString touchIconFrom(const QByteArray &html, const QUrl &page);
};
