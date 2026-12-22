#include "apps.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QIcon>
#include <QImage>
#include <QImageReader>
#include <QSet>
#include <QRegularExpression>
#include <QTextStream>
#include <QUrl>

#include <algorithm>
#include <cmath>

QStringList DesktopApps::dataDirectories() {
    QStringList directories;
    QString home = qEnvironmentVariable("XDG_DATA_HOME");
    directories << (home.isEmpty() ? QDir::homePath() + "/.local/share" : home);
    QString system = qEnvironmentVariable("XDG_DATA_DIRS");
    if (system.isEmpty())
        system = "/usr/local/share:/usr/share";
    directories << system.split(':', Qt::SkipEmptyParts);
    // Flatpak adds its exports to XDG_DATA_DIRS in a login shell, but not
    // always for apps started some other way.
    for (const auto &extra : {QDir::homePath() + "/.local/share/flatpak/exports/share",
                              QString("/var/lib/flatpak/exports/share")})
        if (!directories.contains(extra))
            directories << extra;
    directories.removeDuplicates();
    return directories;
}

AppEntry DesktopApps::read(const QString &path, const QString &id, const QString &language) {
    AppEntry entry;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return entry;
    const QString base = language.section('-', 0, 0);
    QString name, localized, regional, icon;
    bool inMain = false, hidden = false, application = false;
    QTextStream stream(&file);
    while (!stream.atEnd()) {
        const QString line = stream.readLine().trimmed();
        if (line.startsWith('[')) {
            inMain = line == "[Desktop Entry]";
            continue;
        }
        if (!inMain || line.startsWith('#'))
            continue;
        const int equals = line.indexOf('=');
        if (equals < 0)
            continue;
        const QString key = line.left(equals).trimmed(), value = line.mid(equals + 1).trimmed();
        if (key == "Name") name = value;
        else if (!base.isEmpty() && key == "Name[" + base + "]") localized = value;
        else if (!language.isEmpty() && key == "Name[" + QString(language).replace('-', '_') + "]") regional = value;
        else if (key == "Icon") icon = value;
        else if (key == "Type") application = value == "Application";
        else if (key == "Categories") entry.game = value.split(';').contains("Game");
        else if ((key == "NoDisplay" || key == "Hidden") && value == "true") hidden = true;
    }
    if (hidden || !application || name.isEmpty())
        return entry;
    entry.id = id;
    entry.name = !regional.isEmpty() ? regional : !localized.isEmpty() ? localized : name;
    entry.icon = icon;
    return entry;
}

QList<AppEntry> DesktopApps::list(const QString &language, const QStringList &directories) {
    const QStringList roots = directories.isEmpty() ? dataDirectories() : directories;
    QList<AppEntry> apps;
    QSet<QString> seen;
    // Earlier directories win, the way the XDG spec layers them: a user's
    // copy of an entry hides the system one, even when it hides the app.
    for (const auto &root : roots) {
        const QString folder = root + "/applications";
        QDirIterator it(folder, {"*.desktop"}, QDir::Files, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            const QString path = it.next();
            const QString id = QDir(folder).relativeFilePath(path).replace('/', '-');
            if (seen.contains(id))
                continue;
            seen.insert(id);
            AppEntry entry = read(path, id, language);
            if (entry.id.isEmpty())
                continue;
            entry.icon = iconPath(entry.icon, roots);
            apps << entry;
        }
    }
    std::sort(apps.begin(), apps.end(), [](const AppEntry &a, const AppEntry &b) {
        return a.name.localeAwareCompare(b.name) < 0;
    });
    return apps;
}

QString DesktopApps::find(const QString &id, const QStringList &directories) {
    if (id.isEmpty() || QFileInfo(id).fileName() != id)
        return {};
    for (const auto &root : directories.isEmpty() ? dataDirectories() : directories) {
        const QString folder = root + "/applications";
        const QString direct = folder + "/" + id;
        if (QFileInfo(direct).isFile())
            return direct;
        QDirIterator it(folder, {"*.desktop"}, QDir::Files, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            const QString path = it.next();
            if (QDir(folder).relativeFilePath(path).replace('/', '-') == id)
                return path;
        }
    }
    return {};
}

bool DesktopApps::busActivated(const QString &path) {
    QFile file(path);
    if (path.isEmpty() || !file.open(QIODevice::ReadOnly))
        return false;
    static const QRegularExpression key(R"(^DBusActivatable\s*=\s*true\s*$)", QRegularExpression::MultilineOption);
    return key.match(QString::fromUtf8(file.readAll())).hasMatch();
}

QString DesktopApps::iconPath(const QString &icon, const QStringList &directories) {
    if (icon.isEmpty())
        return {};
    if (QFileInfo(icon).isAbsolute())
        return QFileInfo::exists(icon) ? icon : QString();

    static QHash<QString, QString> cache;
    if (cache.contains(icon))
        return cache.value(icon);

    QStringList themes;
    if (!QIcon::themeName().isEmpty())
        themes << QIcon::themeName();
    themes << "hicolor";
    static const QStringList sizes{"scalable", "512x512", "256x256", "192x192", "128x128",
                                   "96x96", "72x72", "64x64", "48x48"};
    QStringList bases = {QDir::homePath() + "/.icons"};
    for (const auto &root : directories.isEmpty() ? dataDirectories() : directories)
        bases << root + "/icons";

    QString found;
    for (const auto &theme : themes) {
        for (const auto &size : sizes) {
            for (const auto &base : bases) {
                for (const auto &extension : {".svg", ".png"}) {
                    const QString path = QString("%1/%2/%3/apps/%4%5").arg(base, theme, size, icon, extension);
                    if (QFileInfo::exists(path)) {
                        found = path;
                        goto done;
                    }
                }
            }
        }
    }
    for (const auto &extension : {".svg", ".png", ".xpm"}) {
        const QString path = "/usr/share/pixmaps/" + icon + extension;
        if (QFileInfo::exists(path)) {
            found = path;
            break;
        }
    }
done:
    cache.insert(icon, found);
    return found;
}

QColor DesktopApps::tintFor(const QString &imagePath) {
    const QColor fallback("#2a2a30");
    QImageReader reader(imagePath);
    reader.setScaledSize(QSize(32, 32));
    const QImage image = reader.read().convertToFormat(QImage::Format_ARGB32);
    if (image.isNull())
        return fallback;

    // Weight each pixel by how colorful and opaque it is, so the white
    // outline or background of a logo does not wash the tint out.
    double weight = 0, hueX = 0, hueY = 0, saturation = 0;
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            const QColor pixel = image.pixelColor(x, y);
            const double w = pixel.alphaF() * pixel.hsvSaturationF() * pixel.valueF();
            if (w < 0.05)
                continue;
            const double angle = pixel.hsvHueF() * 2 * M_PI;
            hueX += std::cos(angle) * w;
            hueY += std::sin(angle) * w;
            saturation += pixel.hsvSaturationF() * w;
            weight += w;
        }
    }
    if (weight < 2) // a grey or black-and-white icon
        return fallback;
    double hue = std::atan2(hueY, hueX) / (2 * M_PI);
    if (hue < 0)
        hue += 1;
    return QColor::fromHsvF(hue, qBound(0.4, saturation / weight, 0.75), 0.3);
}

// Services that make sense on a TV. GeForce NOW and Xbox Cloud only support
// Chromium-based browsers, so they ask for Chromium whatever the default is.
QList<WebService> DesktopApps::webCatalog() {
    return {
        {"Netflix", "https://www.netflix.com", "netflix", "#3a0508", {}},
        {"YouTube", "https://www.youtube.com", "youtube", "#3d0d0a", {}},
        {"YouTube TV", "https://www.youtube.com/tv", "youtube", "#3d0d0a", "firefox"},
        {"Prime Video", "https://www.primevideo.com", "prime-video", "#082a44", {}},
        {"Disney+", "https://www.disneyplus.com", "disney-plus", "#0a1838", {}},
        {"RaiPlay", "https://www.raiplay.it", {}, "#0a2350", {}},
        {"Mediaset Infinity", "https://mediasetinfinity.mediaset.it", {}, "#141d3d", {}},
        {"DAZN", "https://www.dazn.com", {}, "#1e1e1e", {}},
        {"Twitch", "https://www.twitch.tv", "twitch", "#24133f", {}},
        {"Spotify", "https://open.spotify.com", "spotify", "#0b3019", {}},
        {"GeForce NOW", "https://play.geforcenow.com", "nvidia", "#1f3300", "chromium", true},
        {"Xbox Cloud Gaming", "https://www.xbox.com/play", "xbox", "#0c2e0c", "chromium", true},
    };
}

bool DesktopApps::validPackage(const QString &name) {
    static const QRegularExpression valid("^[a-z0-9@_+][a-z0-9@._+-]*$");
    return name.size() <= 128 && valid.match(name).hasMatch();
}

QList<PackageResult> DesktopApps::parsePackageSearch(const QByteArray &output, const QString &words) {
    // Two lines a package: "extra/kodi 21.3-14 (group) [installed]", then
    // its description, indented.
    QList<PackageResult> results;
    for (const auto &line : QString::fromUtf8(output).split('\n')) {
        if (line.startsWith(' ')) {
            if (!results.isEmpty() && results.last().text.isEmpty())
                results.last().text = line.simplified();
            continue;
        }
        const QString id = line.section(' ', 0, 0);
        PackageResult result{id.section('/', 1), id.section('/', 0, 0), {}, line.contains(" [installed")};
        if (validPackage(result.name))
            results << result;
    }
    // pacman sorts by repository; the name asked for comes first, then names
    // that start with it, then names with it inside, then the rest.
    const QString wanted = words.simplified().toLower().replace(' ', '-');
    auto rank = [&wanted](const PackageResult &result) {
        return result.name == wanted ? 0 : result.name.startsWith(wanted) ? 1 : result.name.contains(wanted) ? 2 : 3;
    };
    std::stable_sort(results.begin(), results.end(), [&rank](const PackageResult &a, const PackageResult &b) {
        return rank(a) < rank(b);
    });
    return results;
}

QStringList DesktopApps::launchersIn(const QByteArray &pacmanFiles) {
    QStringList ids;
    for (const auto &line : QString::fromUtf8(pacmanFiles).split('\n')) {
        const QString path = line.section(' ', 1);
        // Only the menu's own folder: subfolders hold helpers, not apps.
        if (path.startsWith("/usr/share/applications/") && path.endsWith(".desktop") && path.count('/') == 4)
            ids << path.section('/', -1);
    }
    return ids;
}

QStringList DesktopApps::webIconSources(const QString &url, const QString &slug) {
    const QUrl parsed(url);
    QStringList sources;
    if (!slug.isEmpty())
        sources << "https://cdn.jsdelivr.net/gh/homarr-labs/dashboard-icons/png/" + slug + ".png";
    sources << "page:" + url
            << parsed.scheme() + "://" + parsed.host() + "/apple-touch-icon.png"
            << "https://www.google.com/s2/favicons?domain=" + QString::fromUtf8(QUrl::toPercentEncoding(url))
                   + "&sz=256";
    return sources;
}

QString DesktopApps::touchIconFrom(const QByteArray &html, const QUrl &page) {
    // Only the head matters, and a page can be huge.
    const QString text = QString::fromUtf8(html.left(100000));
    static const QRegularExpression link(R"(<link\b[^>]*>)", QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression rel(R"(\brel\s*=\s*["'][^"']*apple-touch-icon[^"']*["'])",
                                        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression href(R"(\bhref\s*=\s*["']([^"']+)["'])", QRegularExpression::CaseInsensitiveOption);
    auto it = link.globalMatch(text);
    while (it.hasNext()) {
        const QString tag = it.next().captured(0);
        if (!rel.match(tag).hasMatch())
            continue;
        const auto found = href.match(tag);
        if (!found.hasMatch())
            continue;
        const QUrl icon = page.resolved(QUrl(found.captured(1).replace("&amp;", "&")));
        if (icon.scheme() == "https" || icon.scheme() == "http")
            return icon.toString();
    }
    return {};
}

// Valve's KeyValues text: "key" "value" pairs and nested braces. Only the
// flat pairs of the top object matter for a manifest.
QHash<QString, QString> SteamLibrary::readManifest(const QByteArray &acf) {
    QHash<QString, QString> values;
    static const QRegularExpression pair(R"re(^\s*"([^"]+)"\s+"([^"]*)")re", QRegularExpression::MultilineOption);
    auto it = pair.globalMatch(QString::fromUtf8(acf));
    while (it.hasNext()) {
        const auto match = it.next();
        const QString key = match.captured(1);
        if (!values.contains(key)) // the first is the top level's
            values.insert(key, match.captured(2));
    }
    return values;
}

QStringList SteamLibrary::libraryPaths(const QByteArray &libraryFolders) {
    QStringList paths;
    static const QRegularExpression path(R"re("path"\s+"([^"]+)")re");
    auto it = path.globalMatch(QString::fromUtf8(libraryFolders));
    while (it.hasNext())
        paths << it.next().captured(1).replace("\\\\", "\\");
    paths.removeDuplicates();
    return paths;
}

QList<SteamGame> SteamLibrary::games(const QString &steamRoot) {
    QString root = steamRoot;
    if (root.isEmpty())
        root = qEnvironmentVariable("COUCH_STEAM_ROOT");
    if (root.isEmpty()) {
        for (const QString &directory : {qEnvironmentVariable("XDG_DATA_HOME", QDir::homePath() + "/.local/share") + "/Steam",
                                         QDir::homePath() + "/.steam/steam", QDir::homePath() + "/.steam/root"}) {
            if (QDir(directory + "/steamapps").exists()) {
                root = directory;
                break;
            }
        }
    }
    if (root.isEmpty())
        return {};
    QFile folders(root + "/steamapps/libraryfolders.vdf");
    QStringList libraries{root};
    if (folders.open(QIODevice::ReadOnly))
        libraries << libraryPaths(folders.readAll());
    libraries.removeDuplicates();

    static const QRegularExpression tools("^(Proton|Steam Linux Runtime|Steamworks Common|SteamVR)", QRegularExpression::CaseInsensitiveOption);
    QList<QPair<qint64, SteamGame>> found;
    QSet<QString> seen;
    for (const auto &library : libraries) {
        for (const auto &file : QDir(library + "/steamapps").entryInfoList({"appmanifest_*.acf"}, QDir::Files)) {
            QFile manifest(file.filePath());
            if (!manifest.open(QIODevice::ReadOnly))
                continue;
            const auto values = readManifest(manifest.readAll());
            const QString id = values.value("appid"), name = values.value("name");
            // StateFlags 4 is "fully installed"; anything mid-download waits.
            if (id.isEmpty() || name.isEmpty() || seen.contains(id) || tools.match(name).hasMatch()
                || !(values.value("StateFlags").toInt() & 4))
                continue;
            seen.insert(id);
            SteamGame game{id, name, {}};
            // The upright cover first; a game without one falls back to its
            // wide header, cropped to the middle.
            // Newer Steam keeps them one folder deeper, under a hash.
            const QString cache = root + "/appcache/librarycache/" + id;
            QStringList nested;
            for (const auto &folder : QDir(cache).entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name))
                nested << cache + "/" + folder;
            QStringList candidates{cache + "/library_600x900.jpg", cache + "_library_600x900.jpg"};
            for (const auto &name : {"library_600x900.jpg", "library_capsule.jpg"})
                for (const auto &folder : std::as_const(nested))
                    candidates << folder + "/" + name;
            candidates << cache + "/header.jpg" << cache + "_header.jpg";
            for (const auto &folder : std::as_const(nested))
                candidates << folder + "/library_header.jpg";
            for (const auto &candidate : std::as_const(candidates)) {
                if (QFileInfo::exists(candidate)) {
                    game.art = candidate;
                    break;
                }
            }
            found << qMakePair(values.value("LastPlayed").toLongLong(), game);
        }
    }
    std::sort(found.begin(), found.end(), [](const auto &a, const auto &b) {
        return a.first != b.first ? a.first > b.first : a.second.name.localeAwareCompare(b.second.name) < 0;
    });
    QList<SteamGame> games;
    for (const auto &entry : found)
        games << entry.second;
    return games;
}
