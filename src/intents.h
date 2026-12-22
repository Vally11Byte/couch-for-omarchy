#pragma once

#include <QStringList>

class Intents {
public:
    enum Action { Unknown, Open, YouTube, Volume, Louder, Quieter, Mute, Unmute,
                  Home, Close, Desktop, Pause, Play, Shutdown, Restart, Sleep, Yes, No, Help };
    struct Result {
        Action action = Unknown;
        QString argument;
        double confidence = 0;
    };
    struct Match {
        int index = -1;
        double confidence = 0;
    };

    static Result parse(const QString &sentence);
    // Candidates are supplied in preference order for equally good matches.
    static Match match(const QString &name, const QStringList &candidates);
};
