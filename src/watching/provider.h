#pragma once

#include <QDateTime>
#include <QJsonObject>
#include <QObject>
#include <QUrl>
#include <functional>
#include <optional>

struct WatchItem {
    QString provider;
    QString id;
    QString title;
    QString subtitle;
    QString episode; // "S2 E5", empty for a film
    double position = 0;
    double duration = 0;
    QUrl art;
    QDateTime lastPlayed;
};

class WatchProvider : public QObject {
public:
    using Items = QList<WatchItem>;
    using Completion = std::function<void(std::optional<Items>)>;
    using Launch = std::function<void(const QString &, const QStringList &)>;
    using Failure = std::function<void(const QString &)>;

    using QObject::QObject;
    virtual QString id() const = 0;
    virtual QString name() const = 0;
    virtual void configure(const QJsonObject &config) = 0;
    virtual bool configured() const = 0;
    virtual void refresh(Completion done) = 0;
    virtual void play(const WatchItem &item) = 0;

    Launch launch;
    Failure failure;
    std::function<void()> updated;
};
