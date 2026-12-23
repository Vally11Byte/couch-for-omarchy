#pragma once

#include <QStringList>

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
    static Result parse(const QString &sentence);
    // Candidates are supplied in preference order for equally good matches.
    static Match match(const QString &name, const QStringList &candidates);

    // What to watch: "il film di Minecraft" is Minecraft, and surely a film.
    struct Title {
        enum Kind { Any, Film, Series };
        QString name;
        Kind kind = Any;
        bool library = false; // said to be one, or to be on Jellyfin or Kodi
    };
    static Title title(const QString &spoken);
    // Like match, but a few of a title's words are enough too.
    static Match matchTitle(const QString &name, const QStringList &titles);
};
