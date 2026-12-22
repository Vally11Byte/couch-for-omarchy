// Theme watching follows Omacut (MIT, David Heinemeier Hansson).
#include "theme.h"

#include "hyprland.h"

#include <QColor>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <cmath>

Theme::Theme(const QString &directory, QObject *parent)
    : QObject(parent),
      m_directory(directory.isEmpty() ? QDir::homePath() + "/.local/state/omarchy/current" : directory) {
    m_debounce.setSingleShot(true);
    m_debounce.setInterval(80);
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, this, [this] { m_debounce.start(); });
    connect(&m_watcher, &QFileSystemWatcher::fileChanged, this, [this] { m_debounce.start(); });
    connect(&m_debounce, &QTimer::timeout, this, &Theme::reload);

    // Corners and motion follow Hyprland's effective settings, which themes
    // and personal overrides can both set, so ask Hyprland rather than read
    // its config; again whenever it reloads (Couch calls refreshHyprland).
    // Without Hyprland the corners stay sharp, like Omarchy's default.
    m_systemTheme = directory.isEmpty();
    m_live = m_systemTheme && !qEnvironmentVariableIsEmpty("HYPRLAND_INSTANCE_SIGNATURE");
    connect(&m_fontProcess, &QProcess::finished, this, [this](int code, QProcess::ExitStatus status) {
        const QString family = QString::fromUtf8(m_fontProcess.readAllStandardOutput()).trimmed();
        if (status == QProcess::NormalExit && code == 0 && !family.isEmpty() && family != m_fontFamily) {
            m_fontFamily = family;
            emit changed();
        }
        if (m_fontRefreshPending)
            refreshFont();
    });
    reload();
    refreshHyprland();
}

void Theme::refreshHyprland() {
    if (!m_live)
        return;
    const auto revision = ++m_hyprlandRevision;
    auto read = [this, revision](const QString &option, auto apply) {
        Hyprland::request(this, "j/getoption " + option, [this, revision, apply](QByteArray reply) {
            if (revision == m_hyprlandRevision && apply(QJsonDocument::fromJson(reply).object()))
                emit changed();
        });
    };
    read("decoration:rounding", [this](const QJsonObject &object) {
        const int radius = object.value("int").toInt(-1);
        if (radius < 0 || radius == m_radius)
            return false;
        m_radius = radius;
        return true;
    });
    read("animations:enabled", [this](const QJsonObject &object) {
        const auto value = object.value("int");
        if (!value.isDouble() || (value.toInt() != 0) == m_motion)
            return false;
        m_motion = value.toInt() != 0;
        return true;
    });
    read("general:gaps_out", [this](const QJsonObject &object) {
        static const QRegularExpression number(R"(-?\d+(?:\.\d+)?)");
        const auto firstGap = number.match(object.value("css").toString());
        const double gap = firstGap.hasMatch() ? firstGap.captured().toDouble() : object.value("int").toDouble(-1);
        if (gap < 0 || qRound(gap / 2) == m_gapsOut)
            return false;
        m_gapsOut = qRound(gap / 2);
        return true;
    });
}

// The dark side of the theme with some accent mixed in, kept dark enough
// for light text even when the theme's own dark is not.
QColor Theme::tileColor(const QColor &dark, const QColor &accent, double share) {
    QColor base = dark.toHsl();
    if (base.lightnessF() > 0.2)
        base.setHslF(base.hslHueF(), base.hslSaturationF(), 0.2);
    const QColor mixed = QColor::fromRgbF(base.redF() * (1 - share) + accent.redF() * share,
                                          base.greenF() * (1 - share) + accent.greenF() * share,
                                          base.blueF() * (1 - share) + accent.blueF() * share);
    return mixed.toRgb();
}

QString Theme::readColor(const QString &path, const QString &key, const QString &fallback) {
    QFile file(path);
    if (file.open(QIODevice::ReadOnly)) {
        const QRegularExpression expression(QString(R"re(^\s*%1\s*=\s*["'](#[0-9a-fA-F]{6})["'])re").arg(key),
                                            QRegularExpression::MultilineOption);
        const auto match = expression.match(QString::fromUtf8(file.readAll()));
        if (match.hasMatch())
            return match.captured(1);
    }
    return fallback;
}

QColor Theme::panel() const {
    return withAlpha(m_panel, m_panel.alphaF() * (m_glassy ? 0.82 : 1.0));
}

QString Theme::readAccent(const QString &path) {
    QFile file(path);
    if (file.open(QIODevice::ReadOnly)) {
        const QRegularExpression expression(R"re(^\s*accent\s*=\s*["'](#[0-9a-fA-F]{6})["'])re",
                                            QRegularExpression::MultilineOption);
        const auto match = expression.match(QString::fromUtf8(file.readAll()));
        if (match.hasMatch())
            return match.captured(1);
    }
    return "#FFD60A";
}

// Black or white, whichever reads on the accent (WCAG relative luminance).
QString Theme::accentForeground() const {
    const QColor c(m_accent);
    auto linear = [](double v) { return v <= .04045 ? v / 12.92 : std::pow((v + .055) / 1.055, 2.4); };
    const double luminance = .2126 * linear(c.redF()) + .7152 * linear(c.greenF()) + .0722 * linear(c.blueF());
    return luminance > .179 ? "black" : "white";
}

// The shell uses flat scalar tokens from these TOML sections. Keep hashes
// inside quoted colors while allowing comments after either kind of value.
static QMap<QString, QString> shellValues(const QString &path) {
    QFile file(path);
    QMap<QString, QString> values;
    if (!file.open(QIODevice::ReadOnly))
        return values;
    static const QRegularExpression section(R"(^\s*\[([\w-]+)\])");
    static const QRegularExpression entry(R"re(^\s*([\w-]+)\s*=\s*(?:"([^"]*)"|'([^']*)'|([^#]+)))re");
    QString prefix;
    while (!file.atEnd()) {
        const QString line = QString::fromUtf8(file.readLine());
        const auto heading = section.match(line);
        if (heading.hasMatch()) {
            prefix = heading.captured(1) + ".";
            continue;
        }
        const auto match = entry.match(line);
        if (match.hasMatch())
            values.insert(prefix + match.captured(1),
                          (match.captured(2) + match.captured(3) + match.captured(4)).trimmed());
    }
    return values;
}

static double shellNumber(const QMap<QString, QString> &values, const QString &key, double fallback) {
    bool ok = false;
    const double value = values.value(key).toDouble(&ok);
    return ok && std::isfinite(value) ? value : fallback;
}

static QColor shellColor(const QString &token, const QMap<QString, QColor> &roles, const QColor &fallback) {
    const QString role = token.trimmed().toLower();
    if (roles.contains(role))
        return roles.value(role);
    // Couch's panels use a flat border. Match the shell's first-stop color
    // when a theme supplies a Hyprland gradient.
    static const QRegularExpression rgba(R"(^rgba?\(([0-9a-f]{6})([0-9a-f]{2})?\))");
    const auto match = rgba.match(role);
    if (match.hasMatch())
        return QColor("#" + match.captured(2) + match.captured(1));
    QColor color(role.section(' ', 0, 0));
    if (role.startsWith('#') && role.size() == 9)
        color = QColor("#" + role.right(2) + role.mid(1, 6));
    return color.isValid() ? color : fallback;
}

void Theme::refreshFont() {
    if (m_fontProcess.state() != QProcess::NotRunning) {
        m_fontRefreshPending = true;
        return;
    }
    m_fontRefreshPending = false;
    m_fontProcess.start("omarchy-font-current", {});
}

void Theme::refreshWallpaper() {
    const QFileInfo info(QFileInfo(m_directory + "/background").canonicalFilePath());
    QUrl wallpaper;
    if (info.isFile()) {
        wallpaper = QUrl::fromLocalFile(info.absoluteFilePath());
        // Replacing the image in place must invalidate a QML Image source too.
        wallpaper.setQuery(QString("v=%1-%2").arg(info.lastModified().toMSecsSinceEpoch()).arg(info.size()));
    }
    if (wallpaper != m_wallpaper) {
        m_wallpaper = wallpaper;
        emit wallpaperChanged();
    }
}

void Theme::reload() {
    const auto paths = m_watcher.files() + m_watcher.directories();
    if (!paths.isEmpty())
        m_watcher.removePaths(paths);

    // A theme switch replaces symlinks and files, so watch the parents too and
    // re-arm after every change. Watching the nearest existing ancestor means
    // installing Omarchy later works without restarting the app.
    QString ancestor = m_directory;
    while (!QFileInfo::exists(ancestor) && ancestor != "/")
        ancestor = QFileInfo(ancestor).absolutePath();
    // The Glassy switch is a file in Omarchy's toggles; watch where it appears.
    const QString wallpaperPath = QFileInfo(m_directory + "/background").canonicalFilePath();
    QStringList candidates{ancestor, QFileInfo(ancestor).absolutePath(), m_directory,
                           m_directory + "/theme", m_directory + "/theme/colors.toml",
                           m_directory + "/theme/shell.toml", m_directory + "/../toggles/hypr"};
    if (m_systemTheme) {
        // omarchy-font-set writes the font here, so a font picked from
        // Omarchy's menu shows at once. ~/.config itself is watched only until
        // the folder exists: other apps change it all the time.
        const QString fontConfig = QDir::homePath() + "/.config/fontconfig";
        candidates << fontConfig << fontConfig + "/fonts.conf";
        if (!QFileInfo::exists(fontConfig))
            candidates << QFileInfo(fontConfig).absolutePath();
    }
    if (!wallpaperPath.isEmpty())
        candidates << wallpaperPath << QFileInfo(wallpaperPath).absolutePath();
    candidates.removeDuplicates();
    for (const auto &path : candidates)
        if (QFileInfo::exists(path))
            m_watcher.addPath(path);

    const QString colors = m_directory + "/theme/colors.toml";
    const auto accent = readAccent(colors);
    const QColor background(readColor(colors, "background", readColor(colors, "color0", "#0b0b0d")));
    const QColor foreground(readColor(colors, "foreground", readColor(colors, "color7", "#ffffff")));
    // A theme marks itself light; without the mark, judge by its background.
    QFile file(colors);
    bool light = background.lightnessF() > 0.6;
    if (file.open(QIODevice::ReadOnly)) {
        const QString text = QString::fromUtf8(file.readAll());
        if (text.contains(QRegularExpression(R"re(^\s*mode\s*=\s*"light")re", QRegularExpression::MultilineOption)))
            light = true;
        else if (text.contains(QRegularExpression(R"re(^\s*mode\s*=\s*"dark")re", QRegularExpression::MultilineOption)))
            light = false;
    }
    const bool glassy = QFileInfo::exists(m_directory + "/../toggles/hypr/window-glassy.lua");
    const auto shell = shellValues(m_directory + "/theme/shell.toml");
    const QColor selection(readColor(colors, "selection", accent));
    const QColor muted(readColor(colors, "muted", readColor(colors, "color8", foreground.name())));
    const QColor darkBackground(readColor(colors, "dark_background", background.darker(115).name()));
    const QColor lighterBackground(readColor(colors, "lighter_background", background.name()));
    const QColor urgent(readColor(colors, "red", readColor(colors, "color1", "#a55555")));
    const QColor warning(readColor(colors, "yellow", readColor(colors, "color3", "#c9a227")));
    const QColor positive(readColor(colors, "green", readColor(colors, "color2", "#5f9e5f")));
    const QColor activeBorder(readColor(colors, "active_border_color", accent));
    const QMap<QString, QColor> roles{{"foreground", foreground}, {"text", foreground},
                                       {"background", background}, {"accent", QColor(accent)},
                                       {"urgent", urgent}, {"muted", muted}, {"selection", selection}};
    const QColor popupBackground = shellColor(shell.value("popups.background"), roles, lighterBackground);
    const QColor panel = withAlpha(popupBackground, popupBackground.alphaF()
        * qBound(0.0, shellNumber(shell, "popups.background-alpha", 1), 1.0));
    const QColor hyprBorder = shellColor(shell.value("hyprland.active-border"), roles, activeBorder);
    const QString borderToken = shell.value("popups.border", "hyprland.active-border");
    const QColor popupBorder = shellColor(shell.value(borderToken, borderToken), roles, hyprBorder);
    const QColor panelBorder = withAlpha(popupBorder, popupBorder.alphaF()
        * qBound(0.0, shellNumber(shell, "popups.border-alpha", 1), 1.0));
    double spacing = shellNumber(shell, "spacing.scale", 1);
    if (shell.value("spacing.scale-with-font") != "false")
        spacing *= qMax(1.0, shellNumber(shell, "font.base-size", 12)) / 12;
    const int borderWidth = qMax(0, qRound(shellNumber(shell, "popups.border-width",
        shellNumber(shell, "hyprland.active-border-width", qMax(1, qRound(2 * spacing))))));

    auto state = [&](const QString &name, const QColor &fallbackColor, double fill, double border,
                     int width) {
        const QString key = "controls." + name;
        const QColor color = shellColor(shell.value(key + "-color"), roles, fallbackColor);
        const QColor outline = shellColor(shell.value(key + "-border"), roles, color);
        const double fillAlpha = qBound(0.0, shellNumber(shell, key + "-fill-alpha", fill), 1.0);
        const double borderAlpha = qBound(0.0, shellNumber(shell, key + "-border-alpha", border), 1.0);
        return QVariantMap{{"color", color}, {"fillAlpha", fillAlpha}, {"borderAlpha", borderAlpha},
                           {"fill", withAlpha(color, color.alphaF() * fillAlpha)},
                           {"border", withAlpha(outline, outline.alphaF() * borderAlpha)},
                           {"width", qMax(0, qRound(shellNumber(shell, key + "-border-width", width)))}};
    };
    const auto normal = state("normal", foreground, 0.04, 0.4, 1);
    const auto hover = state("hover-cursor", foreground, 0.08, 0.25, normal.value("width").toInt());
    const auto focus = state("focus", hover.value("color").value<QColor>(), hover.value("fillAlpha").toDouble(),
                             hover.value("borderAlpha").toDouble(), hover.value("width").toInt());
    const QVariantMap states{{"normal", normal}, {"hover", hover}, {"focus", focus},
                             {"selected", state("selected", foreground, 0.18, 1, 0)},
                             {"pressed", state("pressed", hover.value("color").value<QColor>(), 0.22, 0, 0)},
                             {"selection", state("selection", foreground, 0.35, 0, 0)}};
    if (accent != m_accent || background != m_background || foreground != m_foreground
            || light != m_light || glassy != m_glassy || selection != m_selection || muted != m_muted
            || darkBackground != m_darkBackground || lighterBackground != m_lighterBackground
            || urgent != m_urgent || warning != m_warning || positive != m_positive || activeBorder != m_activeBorder || panelBorder != m_panelBorder
            || borderWidth != m_borderWidth || panel != m_panel || states != m_states) {
        emit aboutToChange();
        m_accent = accent;
        m_background = background;
        m_foreground = foreground;
        m_light = light;
        m_glassy = glassy;
        m_selection = selection;
        m_muted = muted;
        m_darkBackground = darkBackground;
        m_lighterBackground = lighterBackground;
        m_urgent = urgent;
        m_warning = warning;
        m_positive = positive;
        m_activeBorder = activeBorder;
        m_panelBorder = panelBorder;
        m_panel = panel;
        m_borderWidth = borderWidth;
        m_states = states;
        emit changed();
    }
    refreshWallpaper();
    if (m_systemTheme)
        refreshFont();
}

QString Theme::glyphFor(const QString &name) {
    // Material Design icons from the Nerd Font, except the speaker, which
    // is Font Awesome's in Omarchy's audio panel.
    static const QHash<QString, char32_t> glyphs{
        {"bluetooth", 0xf00af}, {"bolt", 0xf0241}, {"cloud", 0xf015f},
        {"coffee", 0xef59},       // Omarchy's stay-awake mug
        {"desktop", 0xf0379}, {"file", 0xf0214}, {"film", 0xf0230},
        {"folder", 0xf024b}, {"gamepad", 0xf0297}, {"globe", 0xf01e7},
        {"lock", 0xf033e}, {"mic", 0xf036c}, {"mic-off", 0xf036d},
        {"moon", 0xf0594}, {"music", 0xf075a}, {"output", 0xf04c3},
        {"pause", 0xf03e4}, {"photo", 0xf02e9}, {"play", 0xf040a},
        {"plug", 0xf06a5}, {"plus", 0xf0415}, {"power", 0xf0425},
        {"quit", 0xf0343}, {"restart", 0xf0709}, {"search", 0xf0349},
        {"settings", 0xf0493}, {"sleep", 0xf0904}, {"stream", 0xf0118},
        {"terminal", 0xf07b7}, {"tv", 0xf0502}, {"usb", 0xf0553},
        {"volume", 0xf028}, {"volume-off", 0xeee8}, {"wifi", 0xf05a9},
        // The home's sections and its top bar.
        {"resume", 0xf02da}, {"apps", 0xf003b}, {"row", 0xf00c0},
        {"tune", 0xf062e}, {"update", 0xf06b0}, {"mouse", 0xf037d},
        {"eye-off", 0xf0209}, {"check", 0xf012c}, {"chevron", 0xf0142},
        // Glyphs a row of the user's own can wear (Tiles::rowIcons).
        {"star", 0xf04ce}, {"heart", 0xf02d1}, {"kids", 0xf02e7}, {"book", 0xf14f7},
        {"sport", 0xf04b8}, {"food", 0xf025a}, {"school", 0xf0474}, {"news", 0xf0395},
        {"trophy", 0xf0538}, {"podcast", 0xf0994}, {"compass", 0xf018b}, {"work", 0xf00d6},
        {"home", 0xf02dc},
        // The panel over an app.
        {"keyboard", 0xf030c}, {"close", 0xf0156}, {"force", 0xf0159}, {"help", 0xf02d7},
        {"switch", 0xf04e1}, {"back", 0xf0311},
        // About and the release notes.
        {"info", 0xf02fd}, {"gift", 0xf02a1},
        // The apps Couch installs.
        {"download", 0xf01da},
    };
    const auto found = glyphs.constFind(name);
    return found == glyphs.cend() ? QString() : QString(QChar::fromUcs4(*found));
}
