#pragma once

#include <QNetworkAccessManager>
#include <QObject>

// The Firefox profile web tiles run in. It is Couch's own, apart from the
// desktop Firefox, so the TV keeps its logins, plays DRM video, decodes in
// hardware, skips first-run pages, and blocks ads with uBlock Origin.
class WebProfile : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString ublock READ ublock NOTIFY changed)

public:
    // `tv` is for pages that open only on a TV (Tiles::tvPage).
    explicit WebProfile(const QString &directory = {}, QObject *parent = nullptr, bool tv = false);

    QString directory() const { return m_directory; }
    // "ready", "downloading", "failed", or "missing".
    QString ublock() const { return m_ublock; }

    // Writes the preferences and fetches uBlock Origin when it is missing.
    // Safe to call before every launch.
    Q_INVOKABLE void prepare();


    // widevineMissing adds the line that makes Firefox fetch it at once.
    static QByteArray preferences(bool widevineMissing = false, bool tv = false);
    // Firefox downloads Widevine into the profile; true once it is there.
    static bool hasWidevine(const QString &directory);
    static QString extensionFile(const QString &directory);

signals:
    void changed();

private:
    void setUblock(const QString &state);

    QString m_directory;
    bool m_tv;
    QString m_ublock = "missing";
    QNetworkAccessManager m_network;
};
