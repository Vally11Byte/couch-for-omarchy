#pragma once

#include <QByteArray>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QObject>
#include <QPointer>
#include <QStringList>
#include <QUrl>

#include <functional>

// What the assistant can look up before it answers: the weather, from where
// Omarchy takes it, and the web, through the user's own SearXNG. One thing at
// a time; the words come back as text for the model.
class Lookup : public QObject {
    Q_OBJECT
    // The search server as last tried from Settings: "", "trying", "works", or what is wrong.
    Q_PROPERTY(QString searchState READ searchState NOTIFY searchStateChanged)

public:
    // `text` for the model, or a `problem` for the user.
    struct Outcome { QString text, problem; };
    using Done = std::function<void(const Outcome &)>;
    struct Result { QString title, text; QUrl url; };

    explicit Lookup(QObject *parent = nullptr) : QObject(parent) {}

    QString searchState() const { return m_searchState; }
    bool searches() const { return !m_searchUrl.isEmpty(); }
    // The server, and the language to look in ("it"; empty for any).
    void configure(const QString &searchUrl, const QString &language);
    Q_INVOKABLE void trySearch(const QString &url);
    void search(const QString &words, Done done);
    // Pictures for each of a few searches, as their addresses.
    void images(const QStringList &searches, Done done);
    // Opens one of the last search's results, by its number; no other page.
    void read(int number, Done done);
    void weather(const QString &place, Done done);
    void cancel();

    // A SearXNG address as typed, made whole; empty if it is not one.
    Q_INVOKABLE static QString searchAddress(const QString &typed);
    static QUrl searchQuery(const QString &server, const QString &words, const QString &language, const QString &category = {});
    // The results worth reading, and the text the model gets of them.
    static QList<Result> parseResults(const QByteArray &json, QString *text);
    // The addresses of the pictures a search for images found, at most `most`.
    static QStringList parseImages(const QByteArray &json, int most);
    static QString parseWeather(const QByteArray &json, const QString &place);
    static QString pageText(const QByteArray &html, const QByteArray &contentType);
    // A page of the open web: a result must not reach into the home network.
    static bool publicPage(const QUrl &url);
    static QString searchProblem(int status, const QString &server, const QByteArray &body);

signals:
    void searchStateChanged();

private:
    void fetch(const QNetworkRequest &request, qint64 most, std::function<void(int, const QByteArray &, const QByteArray &)> done);
    void fetchWeather(const QString &place, Done done);

    QNetworkAccessManager m_network;
    QPointer<QNetworkReply> m_reply;
    int m_turn = 0; // tells an answer that is no longer wanted
    QString m_searchUrl, m_language, m_searchState;
    QList<Result> m_results;
};
