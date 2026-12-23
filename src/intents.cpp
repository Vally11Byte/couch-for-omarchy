#include "intents.h"

#include <QRegularExpression>
#include <QHash>
#include <QList>
#include <algorithm>

QString Intents::folded(const QString &text) {
    QString result;
    for (const auto c : text.toCaseFolded().normalized(QString::NormalizationForm_D)) {
        if (c.category() == QChar::Mark_NonSpacing)
            continue;
        result += c.isLetterOrNumber() ? c : QChar(' ');
    }
    return result.simplified();
}

namespace {

const QRegularExpression filler(R"(\b(?:per favore|please|puoi|can you)\b)");
const QRegularExpression article(R"(^(?:(?:the|il|lo|la|i|gli|le|un|una|l) )+)");

QString withoutArticle(QString text) {
    return text.remove(article);
}

double similarity(const QString &query, const QString &name) {
    if (query == name)
        return 1;
    if (name.startsWith(query + ' ') && query.size() >= 4)
        return 0.89;

    QList<qsizetype> row(name.size() + 1);
    for (qsizetype j = 0; j <= name.size(); ++j)
        row[j] = j;
    for (qsizetype i = 0; i < query.size(); ++i) {
        qsizetype diagonal = row[0]++;
        for (qsizetype j = 0; j < name.size(); ++j) {
            const auto previous = row[j + 1];
            row[j + 1] = qMin(qMin(row[j] + 1, previous + 1), diagonal + (query[i] != name[j]));
            diagonal = previous;
        }
    }
    return 1.0 - double(row.last()) / qMax(query.size(), name.size());
}
}

Intents::Result Intents::parse(const QString &sentence) {
    const QString command = withoutArticle(folded(sentence).remove(filler).simplified());
    static const QHash<QString, Action> commands{
        {"home", Home}, {"torna alla home", Home}, {"go home", Home},
        {"chiudi", Close}, {"close", Close}, {"desktop", Desktop},
        {"pausa", Pause}, {"pause", Pause}, {"riprendi", Play}, {"play", Play}, {"resume", Play}, {"continua", Play}, {"continue", Play},
        {"muto", Mute}, {"mute", Mute}, {"togli il muto", Unmute}, {"togli muto", Unmute}, {"unmute", Unmute},
        {"alza il volume", Louder}, {"alza volume", Louder}, {"volume up", Louder},
        {"abbassa il volume", Quieter}, {"abbassa volume", Quieter}, {"volume down", Quieter},
        {"spegni", Shutdown}, {"shut down", Shutdown}, {"shutdown", Shutdown},
        {"riavvia", Restart}, {"restart", Restart}, {"sospendi", Sleep}, {"sleep", Sleep},
        {"si", Yes}, {"yes", Yes}, {"confermo", Yes}, {"conferma", Yes}, {"confirm", Yes},
        {"no", No}, {"annulla", No}, {"cancel", No}, {"lascia stare", No}, {"never mind", No},
        {"aiuto", Help}, {"cosa posso dire", Help}, {"comandi", Help}, {"help", Help},
        {"what can i say", Help}, {"commands", Help}
    };
    if (commands.contains(command))
        return {commands.value(command), {}, 1};

    static const QRegularExpression volume(R"(^volume ([0-9]{1,3})(?: percento| percent)?$)");
    const auto level = volume.match(command);
    static const QRegularExpression signedNumber(R"([+−-]\s*[0-9])");
    if (level.hasMatch() && level.captured(1).toInt() <= 100 && !sentence.contains(signedNumber))
        return {Volume, level.captured(1), 1};

    // "Search cats on YouTube" or "search on YouTube cats". Matched on the
    // sentence as spoken, to keep the query's punctuation and accents.
    static const QString verb = R"(^[\s\W]*(?:(?:per favore|please|puoi|can you)\b[\s,]*)*(?:cerca(?:mi)?|trova(?:mi)?|search|find)";
    static const QString site = R"(\s+(?:su|on)\s+you\s*tube(?:\s+tv)?\b)";
    static const QRegularExpression before(verb + R"(|metti(?:mi)?|guarda|play|watch)\b[\s,]+(?:for\s+)?(.+?))" + site + R"([\s\W]*$)",
                                           QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression after(verb + R"()\b)" + site + R"([\s,:]+(?:for\s+)?(.+)$)",
                                          QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression politeEnd(R"([\s,.!?…]*\b(?:please|per favore)[\s\W]*$)",
                                              QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression politeStart(R"(^(?:please|per favore)\b[\s,]*)", QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression fullStop(R"([\s.,!?…]+$)");
    const QString spoken = QString(sentence).remove(politeEnd);
    auto search = before.match(spoken);
    if (!search.hasMatch())
        search = after.match(spoken);
    if (search.hasMatch()) {
        const QString query = search.captured(1).trimmed().remove(politeStart).remove(politeEnd).remove(fullStop);
        if (!query.isEmpty())
            return {YouTube, query, 1};
    }

    // "Keep watching", "resume the film", "resume what I was watching".
    static const QRegularExpression resume(R"(^(?:riprendi(?:mi)?|continua|resume|continue|keep)(?: (?:a )?(?:vedere|guardare|watching))?(?: (.+))?$)");
    static const QRegularExpression unnamed(R"(^(?:(?:quello|cio|what|da dove|where)(?: .*)?|da (?:li|qui))$)");
    if (const auto again = resume.match(command); again.hasMatch()) {
        const QString what = again.captured(1);
        return {Resume, what.contains(unnamed) ? QString() : what, 1};
    }

    static const QRegularExpression open(R"(^(?:apri(?:mi)?|metti(?:mi)?|avvia(?:mi)?|riproduci|guarda|guardiamo|fammi (?:vedere|guardare|partire)|fai partire|)"
                                         R"((?:voglio|vorrei) (?:vedere|guardare)|open|play|watch|put on|start|show me|i want to (?:see|watch)) (.+)$)");
    const auto app = open.match(command);
    if (app.hasMatch())
        return {Open, app.captured(1), 1};
    return {};
}

Intents::Match Intents::match(const QString &name, const QStringList &candidates) {
    static const QRegularExpression qualifier(R"(^(?:app|game|gioco) )");
    const QString query = withoutArticle(withoutArticle(folded(name)).remove(qualifier));
    Match best;
    if (query.isEmpty())
        return best;
    for (qsizetype i = 0; i < candidates.size(); ++i) {
        const QString candidate = withoutArticle(folded(candidates[i]));
        const double score = similarity(query, candidate);
        if (score >= 0.72 && score > best.confidence)
            best = {int(i), score};
    }
    return best;
}

Intents::Title Intents::title(const QString &spoken) {
    Title result;
    QString text = withoutArticle(folded(spoken));
    static const QRegularExpression server(R"( (?:su|da|on|from) (?:jellyfin|kodi)$)");
    if (text.contains(server)) {
        text.remove(server);
        result.library = true;
    }
    static const QRegularExpression episode(R"(^(?:(?:prossim[oa]|next|ultim[oa]) )?(?:episodio|puntata|episode)(?: |$)(?:(?:di|d|del|dell|dello|della|dei|degli|delle|of) )?)");
    static const QRegularExpression series(R"(^(?:serie(?: tv)?|telefilm|tv series|tv show|series|show)(?: |$)(?:(?:di|d|del|dell|dello|della|dei|degli|delle|su|about|called) )?)");
    static const QRegularExpression film(R"(^(?:film|movie)(?: |$)(?:(?:di|d|del|dell|dello|della|dei|degli|delle|su|about|called) )?)");
    static const QRegularExpression filmLast(R"( (?:film|movie)$)");
    const auto cut = [&](const QRegularExpression &words, Title::Kind kind) {
        if (!text.contains(words))
            return false;
        text.remove(words);
        result.kind = kind;
        result.library = true;
        return true;
    };
    cut(episode, Title::Series) || cut(series, Title::Series) || cut(film, Title::Film) || cut(filmLast, Title::Film);
    result.name = withoutArticle(text.simplified());
    return result;
}

Intents::Match Intents::matchTitle(const QString &name, const QStringList &titles) {
    Match best = match(name, titles);
    const QString query = withoutArticle(folded(name));
    const QStringList words = query.split(' ', Qt::SkipEmptyParts);
    if (words.isEmpty())
        return best;
    for (qsizetype i = 0; i < titles.size(); ++i) {
        const QString title = withoutArticle(folded(titles[i]));
        const QStringList has = title.split(' ');
        if (!std::all_of(words.cbegin(), words.cend(), [&](const QString &word) { return has.contains(word); }))
            continue;
        const double score = 0.75 + 0.25 * qMin(1.0, double(query.size()) / title.size());
        if (score > best.confidence)
            best = {int(i), score};
    }
    return best;
}
