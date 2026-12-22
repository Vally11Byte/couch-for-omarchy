#include "intents.h"

#include <QRegularExpression>
#include <QHash>
#include <QList>

namespace {
QString folded(const QString &text) {
    QString result;
    for (const auto c : text.toCaseFolded().normalized(QString::NormalizationForm_D)) {
        if (c.category() == QChar::Mark_NonSpacing)
            continue;
        result += c.isLetterOrNumber() ? c : QChar(' ');
    }
    return result.simplified();
}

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
        {"pausa", Pause}, {"pause", Pause}, {"riprendi", Play}, {"play", Play}, {"resume", Play},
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

    static const QRegularExpression open(R"(^(?:apri|metti|avvia|open|play) (.+)$)");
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
