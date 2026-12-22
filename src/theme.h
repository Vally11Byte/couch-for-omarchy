#pragma once

#include <QColor>
#include <QFileSystemWatcher>
#include <QObject>
#include <QProcess>
#include <QTimer>
#include <QUrl>
#include <QVariantMap>

class Theme : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString accent READ accent NOTIFY changed)
    Q_PROPERTY(QString accentForeground READ accentForeground NOTIFY changed)
    Q_PROPERTY(int radius READ radius NOTIFY changed)
    Q_PROPERTY(int gapsOut READ gapsOut NOTIFY changed)
    Q_PROPERTY(int borderWidth READ borderWidth NOTIFY changed)
    Q_PROPERTY(QString fontFamily READ fontFamily NOTIFY changed)
    Q_PROPERTY(QColor selection READ selection NOTIFY changed)
    Q_PROPERTY(QColor muted READ muted NOTIFY changed)
    Q_PROPERTY(QColor darkBackground READ darkBackground NOTIFY changed)
    Q_PROPERTY(QColor lighterBackground READ lighterBackground NOTIFY changed)
    Q_PROPERTY(QColor urgent READ urgent NOTIFY changed)
    // The theme's yellow and green, for levels such as a battery's.
    Q_PROPERTY(QColor warning READ warning NOTIFY changed)
    Q_PROPERTY(QColor positive READ positive NOTIFY changed)
    // A tile with no color or picture of its own, and one for Couch's own
    // actions: always dark, since tiles carry light text, and tinted by the
    // theme's accent.
    Q_PROPERTY(QColor plainTile READ plainTile NOTIFY changed)
    Q_PROPERTY(QColor actionTile READ actionTile NOTIFY changed)
    Q_PROPERTY(QColor activeBorder READ activeBorder NOTIFY changed)
    Q_PROPERTY(QColor panelBorder READ panelBorder NOTIFY changed)
    Q_PROPERTY(QVariantMap states READ states NOTIFY changed)
    Q_PROPERTY(QUrl wallpaper READ wallpaper NOTIFY wallpaperChanged)
    // False when animations are off in Hyprland (omarchy toggle animations).
    Q_PROPERTY(bool motion READ motion NOTIFY changed)
    // The theme's own colors, and the shades Couch draws with: text at
    // three strengths, surfaces for rows and cards, and a scrim for sheets.
    Q_PROPERTY(QColor background READ background NOTIFY changed)
    Q_PROPERTY(QColor foreground READ foreground NOTIFY changed)
    Q_PROPERTY(QColor textMuted READ textMuted NOTIFY changed)
    Q_PROPERTY(QColor textFaint READ textFaint NOTIFY changed)
    Q_PROPERTY(QColor surface READ surface NOTIFY changed)
    Q_PROPERTY(QColor surfaceStrong READ surfaceStrong NOTIFY changed)
    Q_PROPERTY(QColor scrim READ scrim NOTIFY changed)
    Q_PROPERTY(QColor panel READ panel NOTIFY changed)
    Q_PROPERTY(bool light READ light NOTIFY changed)
    // Omarchy's Glassy windows: see-through, with the desktop blurred behind.
    Q_PROPERTY(bool glassy READ glassy NOTIFY changed)

public:
    explicit Theme(const QString &currentDirectory = {}, QObject *parent = nullptr);

    QString accent() const { return m_accent; }
    QString accentForeground() const;
    int radius() const { return m_radius; }
    // Only for checking the look offscreen, where there is no Hyprland to ask.
    void previewRadius(int radius) { m_radius = radius; emit changed(); }
    int gapsOut() const { return m_gapsOut; }
    int borderWidth() const { return m_borderWidth; }
    QString fontFamily() const { return m_fontFamily; }
    QColor selection() const { return m_selection; }
    QColor muted() const { return m_muted; }
    QColor darkBackground() const { return m_darkBackground; }
    QColor lighterBackground() const { return m_lighterBackground; }
    QColor urgent() const { return m_urgent; }
    QColor warning() const { return m_warning; }
    QColor positive() const { return m_positive; }
    QColor plainTile() const { return tileColor(m_light ? m_foreground : m_lighterBackground, QColor(m_accent), 0.08); }
    QColor actionTile() const { return tileColor(m_light ? m_foreground : m_lighterBackground, QColor(m_accent), 0.22); }
    static QColor tileColor(const QColor &dark, const QColor &accent, double share);
    QColor activeBorder() const { return m_activeBorder; }
    QColor panelBorder() const { return m_panelBorder; }
    QVariantMap states() const { return m_states; }
    QUrl wallpaper() const { return m_wallpaper; }
    bool motion() const { return m_motion; }
    QColor background() const { return m_background; }
    QColor foreground() const { return m_foreground; }
    QColor textMuted() const { return withAlpha(m_foreground, 0.78); }
    QColor textFaint() const { return withAlpha(m_foreground, 0.55); }
    QColor surface() const { return withAlpha(m_foreground, m_light ? 0.07 : 0.1); }
    QColor surfaceStrong() const { return withAlpha(m_foreground, m_light ? 0.12 : 0.17); }
    QColor scrim() const { return withAlpha(m_background, m_glassy ? 0.72 : 0.93); }
    QColor panel() const;
    bool light() const { return m_light; }
    bool glassy() const { return m_glassy; }

    // The Nerd Font glyph for one of Couch's icon names: the theme's font
    // draws it, the one Omarchy's bar and panels use, with the same glyph
    // Omarchy picks where it has one. Empty for an unknown name.
    Q_INVOKABLE QString glyph(const QString &name) const { return glyphFor(name); }
    static QString glyphFor(const QString &name);
    static QString readAccent(const QString &path);
    static QString readColor(const QString &path, const QString &key, const QString &fallback);
    static QColor withAlpha(QColor color, double alpha) { color.setAlphaF(alpha); return color; }

    // Reads Hyprland's rounding, outer gaps and animation switch again.
    void refreshHyprland();

signals:
    // Just before new colors apply, so the screen can be pictured as it was.
    void aboutToChange();
    void changed();
    void wallpaperChanged();

private:
    void reload();
    void refreshFont();
    void refreshWallpaper();
    QProcess m_fontProcess;
    bool m_fontRefreshPending = false;
    QString m_fontFamily = "monospace";
    int m_gapsOut = 5, m_borderWidth = 2;
    QColor m_selection, m_muted, m_darkBackground, m_lighterBackground, m_urgent, m_warning, m_positive;
    QColor m_activeBorder, m_panelBorder, m_panel;
    QVariantMap m_states;
    QUrl m_wallpaper;
    QString m_directory;
    QString m_accent = "#FFD60A";
    QColor m_background = QColor("#0b0b0d"), m_foreground = QColor("#ffffff");
    bool m_light = false, m_glassy = false;
    QFileSystemWatcher m_watcher;
    QTimer m_debounce;
    bool m_systemTheme = false;
    quint64 m_hyprlandRevision = 0;
    bool m_live = false; // asks the running Hyprland
    int m_radius = 0;
    bool m_motion = true;
};
