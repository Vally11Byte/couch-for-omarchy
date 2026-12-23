#pragma once

#include <QHash>
#include <QList>
#include <QStringList>
#include <functional>

// One of several things a name may mean, offered for the user to pick.
struct Offer {
    QString name;
    QString text;      // what else tells it apart: a film's year
    QString image;     // its artwork, or its icon
    QString color;     // behind an icon
    bool icon = false; // shown whole on its color, never cropped
    std::function<QString()> pick; // opens it, and says so
};

class Intents {
public:
    enum Action { Unknown, Open, YouTube, Volume, Louder, Quieter, Mute, Unmute,
                  Home, Close, Desktop, Pause, Play, Shutdown, Restart, Sleep, Yes, No, Help,
                  Resume }; // "resume Breaking Bad", or what was being watched, without a name
    struct Result {
        Action action = Unknown;
        QString argument;
        double confidence = 0;
    };
    struct Match {
        int index = -1;
        double confidence = 0;
    };

    // Without capitals, accents, and punctuation.
    static QString folded(const QString &text);
    // The sentence is in the language set below, or in English or Italian;
    // with `english`, as a command of the AI model's, only in those two.
    static Result parse(const QString &sentence, bool english = false);
    // The sections of voice-commands.txt for a language as heard ("de",
    // "auto") on an interface in another or the same one; none for English
    // and Italian, which are always understood.
    static QStringList languagesFor(const QString &heard, const QString &interfaceLanguage);
    static void setLanguages(const QStringList &sections);
    // Every section of voice-commands.txt: code, then key, then phrases.
    static const QHash<QString, QHash<QString, QStringList>> &phrases();
    // Candidates are supplied in preference order for equally good matches.
    static Match match(const QString &name, const QStringList &candidates);
    // What a name may mean among these, best first: "youtube" is YouTube and
    // YouTube TV, "youtube tv" only the second. At most 12.
    static QList<int> choices(const QString &name, const QStringList &candidates);
    // The same for titles, where a few of the words are enough.
    static QList<int> titleChoices(const QString &name, const QStringList &titles);
    // Which of the choices offered was named; -1 when none or several.
    static int pick(const QString &said, const QStringList &names);
    // A sentence without "please" and the like, folded.
    static QString bare(const QString &sentence);

    // What to watch: "il film di Minecraft" is Minecraft, and surely a film.
    struct Title {
        enum Kind { Any, Film, Series };
        QString name;
        QString said; // the name as written, which a server may need
        Kind kind = Any;
        bool library = false; // said to be one, or to be on Jellyfin or Kodi
    };
    static Title title(const QString &spoken);
    // Like match, but a few of a title's words are enough too.
    static Match matchTitle(const QString &name, const QStringList &titles);
};
