#pragma once

#include "intents.h"
#include "lookup.h"

#include <QByteArray>
#include <QDateTime>
#include <QElapsedTimer>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QObject>
#include <QPointer>
#include <QStringList>
#include <QUrl>
#include <QVariantMap>

#include <functional>

// Answers what is not one of Couch's commands, with the AI model the user
// added: any server that speaks OpenAI's chat format (most do, Ollama on this
// PC too), or Anthropic's own. Off until a model is added.
class Assistant : public QObject {
    Q_OBJECT
    // The models a server offers, for picking one while adding it.
    Q_PROPERTY(QStringList models READ models NOTIFY modelsChanged)
    Q_PROPERTY(bool loading READ loading NOTIFY modelsChanged)
    Q_PROPERTY(QString error READ error NOTIFY modelsChanged)
    // The page the model made, in blocks ready to show; empty when there is
    // none. The model writes Markdown and Couch lays it out: nothing the
    // model writes ever runs.
    Q_PROPERTY(QVariantList page READ page NOTIFY pageChanged)
    Q_PROPERTY(bool thinking READ thinking NOTIFY thinkingChanged)

public:
    // A picture, if any, goes with what was asked: the screen, as JPEG.
    struct Turn { QString asked, answered; QByteArray picture = {}; };
    // How to answer, beyond the instructions.
    struct Manner { bool concise = true; QString language; };

    // What is on the PC, for a model the user lets know: the app in front and
    // its window's title, the apps open, and what plays.
    struct Scene { QString front, title; QStringList open, playing; };

    explicit Assistant(const QString &instructionsFile = {}, QObject *parent = nullptr);
    ~Assistant() override;

    bool ready() const { return !m_model.isEmpty() && !m_url.isEmpty(); }
    QStringList models() const { return m_models; }
    bool loading() const { return m_loading; }
    QString error() const { return m_error; }
    QVariantList page() const { return m_pages.isEmpty() ? QVariantList() : m_pages.last(); }
    bool thinking() const { return !m_question.isEmpty(); }
    // A link on the page: an address opens, and "ask:" words go to the model.
    Q_INVOKABLE void follow(const QString &link);
    // "Which one?": several things a name may mean, on a page of Couch's own
    // over any the model made, model or not. A second question replaces the
    // first.
    void offer(const QList<Offer> &offers);
    bool choosing() const { return !m_offers.isEmpty(); }
    // Takes what was said if it names one of the choices, or says no; gives
    // what was done in `outcome`.
    bool choose(const Intents::Result &result, const QString &command, QString *outcome);
    // Put away: something else is opened.
    void dropChoices();
    // The page before, or none.
    Q_INVOKABLE void pageBack();
    Q_INVOKABLE void closePage();
    Q_INVOKABLE void editInstructions();
    void configure(const QString &url, const QString &token, const QString &model);
    void setManner(const Manner &manner) { m_manner = manner; }
    // Empty when the model is not to know what is open.
    void setScene(const QString &scene) { m_scene = scene; }
    // Couch's pages the model reads when it needs them (INFO: <topic>).
    void setInfo(std::function<QString(const QString &)> info) { m_info = std::move(info); }
    // What is wrong with the commands it sends (nothing, when empty): told
    // so, it can write them again.
    void setCheck(std::function<QString(const QStringList &)> check) { m_check = std::move(check); }
    // A picture of the screen, for a model the user lets see it (SCREEN:);
    // none when it is not to. It gives an empty picture if it cannot.
    using Picture = std::function<void(QByteArray)>;
    void setScreen(std::function<void(Picture)> screen) { m_screen = std::move(screen); }
    Lookup *lookup() { return &m_lookup; }
    void ask(const QString &sentence);
    void cancel();
    Q_INVOKABLE void loadModels(const QString &url, const QString &token);
    // An address as typed, made whole; empty if it is not one.
    Q_INVOKABLE static QString address(const QString &typed);
    // Writes Couch's instructions to the file, if the user has none, to edit.
    QString instructionsFile();

    static QString defaultInstructions();
    static QString prompt(const QString &instructions, const Manner &manner, const QDateTime &now);
    // What the model may look up, and how it asks; without a search server
    // only the weather.
    static QString lookups(bool searches, bool screen = false);
    static QString describe(const Scene &scene);
    // `where` says how far each of `watching` is; the rest is their library.
    static QString library(const QStringList &apps, const QStringList &games, const QStringList &watching, const QStringList &where = {},
                           const QStringList &films = {}, const QStringList &series = {}, const QStringList &genres = {});
    // How to make a page, on a background and in colors of the theme.
    static QString pageGuide(const QString &background, const QString &text, const QString &accent);
    // A line of `playing`, from what a player says; empty when nothing is on.
    static QString playing(const QString &status, const QString &title, const QStringList &artists, const QString &album, const QString &player);
    // A line that asks for something to be looked up.
    struct Wish { QString kind, words; };
    static Wish wish(const QString &answer);
    static bool anthropic(const QString &url);
    static QNetworkRequest request(const QString &url, const QString &path, const QString &token);
    // The picture goes with the sentence.
    static QJsonObject body(const QString &url, const QString &model, const QString &prompt,
                            const QList<Turn> &turns, const QString &sentence, const QByteArray &picture = {});
    static QString answer(const QJsonObject &reply);
    // Whether the reply stopped at the length limit, often while the model
    // was still thinking.
    static bool cutShort(const QJsonObject &reply);
    static QStringList parseModels(const QJsonObject &reply);
    // An answer's words, and the page after them if there is one: `closes`
    // for a page put away.
    struct Parts { QString words, page; bool closes = false; };
    static Parts parts(const QString &answer);
    // A page's Markdown in blocks: "text" (Markdown, and the links to pick),
    // "cards" (a list whose items start with a picture), "image", and "svg"
    // (a drawing, as a picture). Only addresses of the open web are kept.
    static QVariantList pageBlocks(const QString &markdown);
    // A link the page may follow: a public address, or "ask:" and words;
    // empty when it is neither.
    static QString pageLink(const QString &link);
    // The command in an answer that is one, in Intents' words; empty otherwise.
    static QStringList commands(const QString &answer);

signals:
    void modelsChanged();
    void answered(const QString &text);
    void commanded(const QStringList &commands);
    void pageChanged();
    void pageOpened();
    // A link on the page to open, an address of the open web.
    void openRequested(const QUrl &url);
    void thinkingChanged();
    void editRequested(const QString &path);
    void failed(const QString &message);
    // What it is doing meanwhile, when an answer takes several steps.
    void progress(const QString &message);
    // The model's server would not take a picture of the screen.
    void pictureRefused();

private:
    QString instructions() const;
    QString writtenFile() const;
    // Whether the instructions file holds what Couch wrote, never edited.
    bool untouched(const QByteArray &content) const;
    void send();
    void received(const QString &words);
    void look(const Wish &wish, const QString &words);
    // Another round of the same question, with something for the model to
    // read; past the last round it fails, saying so.
    void again(const QString &words, const QString &note, const QByteArray &picture = {});
    static QString problem(int status, const QString &url);

    QNetworkAccessManager m_network;
    QPointer<QNetworkReply> m_reply, m_listing;
    QString m_file, m_url, m_token, m_model, m_error;
    QStringList m_models;
    bool m_loading = false;
    Manner m_manner;
    // The last few exchanges, so "and tomorrow?" makes sense; gone after a
    // few quiet minutes.
    QList<Turn> m_turns;
    // The pages shown, the last on top: Back goes to the one before.
    QList<QVariantList> m_pages;
    // What "Which one?" offers, while its page is the one on top.
    QList<Offer> m_offers;
    // The question being answered, and what was looked up for it so far:
    // only the answer stays in the conversation.
    QString m_question, m_scene;
    std::function<QString(const QString &)> m_info;
    std::function<QString(const QStringList &)> m_check;
    std::function<void(Picture)> m_screen;
    bool m_lookedUp = false;
    QList<Turn> m_steps;
    QString m_next;
    QByteArray m_nextPicture;
    int m_round = 0;
    Lookup m_lookup;
    QElapsedTimer m_last;
};
