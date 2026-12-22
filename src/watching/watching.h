#pragma once

#include "provider.h"

#include <QHash>
#include <QVariantList>
#include <memory>
#include <vector>

class Watching : public QObject {
    Q_OBJECT
    Q_PROPERTY(QStringList offlineProviders READ offlineProviders NOTIFY itemsChanged)
    Q_PROPERTY(QVariantList items READ items NOTIFY itemsChanged)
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

    Q_INVOKABLE void refresh();
    Q_INVOKABLE void dismiss(const QString &provider, const QString &id);
    Q_INVOKABLE void play(const QString &provider, const QString &id);
    Q_INVOKABLE void signIn(const QString &url, const QString &user, const QString &password);
    Q_INVOKABLE void signOut();
    Q_INVOKABLE void saveKodi(const QString &url, const QString &user, const QString &password, bool enabled);

signals:
    void itemsChanged();
    void settingsChanged();
    void statusChanged();
    void localKodiReady();
    void playbackFailed(const QString &message);

private:
    WatchProvider *provider(const QString &id) const;
    bool save(const QString &id, const QJsonObject &settings);
    void setStatus(const QString &status, bool busy = false);
    QString m_path;
    QJsonObject m_settings, m_dismissed;
    QStringList m_offline;
    std::vector<std::unique_ptr<WatchProvider>> m_providers;
    QHash<QString, WatchProvider::Items> m_items;
    unsigned m_revision = 0;
    int m_pending = 0;
    bool m_refreshAgain = false;
    bool m_busy = false;
    QString m_status;
};
