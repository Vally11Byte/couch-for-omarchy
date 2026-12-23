#include "intents.h"

#include <QFile>
#include <QRegularExpression>
#include <QSet>
#include <algorithm>
#include <tuple>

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

const QString star = "qqstar", hash = "qqhash", tube = "qqtube";

// Text without capitals, accents, and punctuation, with digits as 0-9, and
// for each character left the one of the original it came from.
struct Folded {
    QString text;
    QList<qsizetype> at;

    void remove(qsizetype from, qsizetype length) {
        text.remove(from, length);
        at.remove(from, length);
        squeeze();
    }
    void keep(qsizetype from, qsizetype length) {
        text = text.mid(from, length);
        at = at.mid(from, length);
        squeeze();
    }
    void squeeze() {
        for (qsizetype i = text.size() - 1; i >= 0; --i)
            if (text[i] == ' ' && (i == 0 || i == text.size() - 1 || text[i - 1] == ' ')) {
                text.remove(i, 1);
                at.remove(i);
            }
    }
};

Folded fold(const QString &original) {
    Folded result;
    for (qsizetype i = 0; i < original.size(); ++i) {
        for (const auto c : QString(original[i]).toCaseFolded().normalized(QString::NormalizationForm_D)) {
            if (c.category() == QChar::Mark_NonSpacing)
                continue;
            // The turned comma of Uzbek's "oʻ" counts as a letter, but it is
            // written as an apostrophe as often.
            const bool apostrophe = c.unicode() == 0x2bb || c.unicode() == 0x2bc;
            result.text += c.isDigit() ? QChar('0' + c.digitValue()) : c.isLetterOrNumber() && !apostrophe ? c : QChar(' ');
            result.at << i;
        }
    }
    result.squeeze();
    return result;
}

// Chinese, Japanese, and Thai are written without spaces.
bool spaceless(QChar c) {
    const ushort u = c.unicode();
    return (u >= 0x3040 && u <= 0x30ff) || (u >= 0x3400 && u <= 0x9fff) || (u >= 0x0e00 && u <= 0x0e7f);
}
// Korean has them, but speech recognition is not steady about where.
bool loose(QChar c) {
    const ushort u = c.unicode();
    return spaceless(c) || (u >= 0x1100 && u <= 0x11ff) || (u >= 0xac00 && u <= 0xd7af);
}

QString packed(QString text) { return text.remove(' '); }

struct Pattern {
    QRegularExpression expression;
    qsizetype literal = 0;
};

struct Language {
    QHash<QString, Intents::Action> fixed; // by the phrase without spaces
    QList<Pattern> volume, youtube, resume, open, server, film, series, episode;
    QSet<QString> films, serials, episodes; // "a film", with no name
    QStringList polite, asking, article, of, unnamed, endings;
    QList<std::pair<QString, QString>> names; // as written here, and as usual
};

// Where `phrase` is in the text as words of its own (anywhere without
// spaces), only at the ends if it may not be in the middle.
void drop(Folded &text, const QStringList &phrases, bool middle, bool end = true) {
    for (const auto &phrase : phrases) {
        for (qsizetype from = 0; (from = text.text.indexOf(phrase, from)) >= 0;) {
            const qsizetype after = from + phrase.size();
            const bool first = from == 0, last = after == text.text.size();
            const bool alone = spaceless(phrase[0]) ? first || last
                : (first || text.text[from - 1] == ' ') && (last || text.text[after] == ' ');
            if (alone && (middle || first || (end && last))) {
                text.remove(from, phrase.size());
                from = 0;
            } else {
                ++from;
            }
        }
    }
}

// How many characters at `from` are a word of the list and the space after.
qsizetype leading(const QString &text, qsizetype from, const QStringList &words) {
    for (const auto &word : words) {
        const bool bare = spaceless(word[0]);
        if (QStringView(text).mid(from).startsWith(bare ? word : word + ' '))
            return word.size() + (bare ? 0 : 1);
    }
    return 0;
}

void dropLeading(Folded &text, const QStringList &words) {
    while (const qsizetype length = leading(text.text, 0, words))
        text.remove(0, length);
}

// Politeness and a leading article say nothing about what is wanted.
Folded command(Folded text, const Language &language) {
    drop(text, language.polite + language.asking, true);
    dropLeading(text, language.article);
    return text;
}

Pattern compile(QString phrase, const Language &language) {
    // Whether the phrase itself has a space before or after each of its
    // places: folding also leaves one where punctuation or a vowel sign was.
    QList<std::pair<bool, bool>> spaced;
    static const QRegularExpression place(R"([*#])");
    for (auto it = place.globalMatch(phrase); it.hasNext();) {
        const auto found = it.next();
        const auto from = found.capturedStart(), after = found.capturedEnd();
        spaced << std::pair{from > 0 && phrase[from - 1].isSpace(), after < phrase.size() && phrase[after].isSpace()};
    }
    phrase.replace("youtube", tube).replace('*', star).replace('#', hash);
    const QString text = command(fold(phrase), language).text;

    QStringList tubes{"you ?tube(?: ?tv)?"};
    for (const auto &[written, usual] : language.names)
        if (usual.startsWith("YouTube"))
            tubes.prepend(QRegularExpression::escape(written));

    Pattern result;
    QString expression;
    int placed = 0;
    QChar before; // the last literal character, or none after a place
    bool afterPlace = false;
    for (qsizetype i = 0; i < text.size();) {
        const QStringView rest = QStringView(text).mid(i);
        const bool name = rest.startsWith(star), number = rest.startsWith(hash), site = rest.startsWith(tube);
        if (name || number) {
            if (!expression.isEmpty() && !expression.endsWith('?') && !expression.endsWith(' '))
                expression += " ?";
            else if (expression.endsWith(' ') && !spaced.value(placed).first)
                expression += '?';
            expression += name ? "(.+?)" : "([0-9]{1,3})";
            i += name ? star.size() : hash.size();
            ++placed;
            before = {};
            afterPlace = true;
            continue;
        }
        const QChar c = text[i];
        if (c == ' ') {
            const bool placeNext = rest.mid(1).startsWith(star) || rest.mid(1).startsWith(hash);
            const bool optional = (afterPlace && !spaced.value(placed - 1).second)
                || (!placeNext && i > 0 && i + 1 < text.size() && loose(text[i - 1]) && loose(text[i + 1]));
            expression += optional ? " ?" : " ";
            before = {};
            afterPlace = false;
            ++i;
            continue;
        }
        if (afterPlace || (!before.isNull() && (loose(before) || loose(c))))
            expression += " ?";
        if (site) {
            expression += "(?:" + tubes.join('|') + ")";
            result.literal += 7;
            before = 'e';
            i += tube.size();
        } else {
            expression += QRegularExpression::escape(QString(c));
            ++result.literal;
            before = c;
            ++i;
        }
        afterPlace = false;
    }
    result.expression.setPattern("^(?:" + expression + ")$");
    return result;
}

Language build(const QList<QHash<QString, QStringList>> &sections) {
    Language language;
    auto all = [&](const QString &key) {
        QStringList phrases;
        for (const auto &section : sections)
            phrases += section.value(key);
        return phrases;
    };
    auto words = [&](const QString &key) {
        QStringList list;
        for (const auto &phrase : all(key))
            list << fold(phrase).text;
        list.removeAll({});
        // The longest first: "tv series" before "tv".
        std::stable_sort(list.begin(), list.end(), [](const auto &a, const auto &b) { return a.size() > b.size(); });
        return list;
    };
    language.polite = words("polite");
    language.asking = words("asking");
    language.article = words("article");
    language.of = words("of");
    language.unnamed = words("unnamed");
    language.endings = words("endings");
    for (const char *usual : {"YouTube TV", "YouTube", "Netflix", "Spotify", "Steam", "Prime Video", "Disney+"})
        for (const auto &written : words(usual))
            language.names << std::pair{written, QString(usual)};
    std::stable_sort(language.names.begin(), language.names.end(), [](const auto &a, const auto &b) { return a.first.size() > b.first.size(); });

    static const std::pair<const char *, Intents::Action> keys[]{
        {"home", Intents::Home}, {"close", Intents::Close}, {"desktop", Intents::Desktop}, {"pause", Intents::Pause},
        {"play", Intents::Play}, {"resume", Intents::Resume}, {"mute", Intents::Mute}, {"unmute", Intents::Unmute},
        {"louder", Intents::Louder}, {"quieter", Intents::Quieter}, {"volume", Intents::Volume},
        {"youtube", Intents::YouTube}, {"open", Intents::Open}, {"shutdown", Intents::Shutdown},
        {"restart", Intents::Restart}, {"sleep", Intents::Sleep}, {"yes", Intents::Yes}, {"no", Intents::No},
        {"help", Intents::Help}};
    auto longest = [](QList<Pattern> &patterns) {
        std::stable_sort(patterns.begin(), patterns.end(), [](const auto &a, const auto &b) { return a.literal > b.literal; });
    };
    for (const auto &[key, action] : keys) {
        for (const auto &phrase : all(key)) {
            if (!phrase.contains('*') && !phrase.contains('#')) {
                language.fixed.insert(packed(command(fold(phrase), language).text), action);
                continue;
            }
            auto &patterns = action == Intents::Volume ? language.volume : action == Intents::YouTube ? language.youtube
                : action == Intents::Resume ? language.resume : language.open;
            patterns << compile(phrase, language);
        }
    }
    for (auto *patterns : {&language.volume, &language.youtube, &language.resume, &language.open})
        longest(*patterns);
    struct Kind { const char *key; QList<Pattern> *patterns; QSet<QString> *bare; };
    for (const auto &kind : {Kind{"server", &language.server, nullptr}, Kind{"film", &language.film, &language.films},
                             Kind{"series", &language.series, &language.serials}, Kind{"episode", &language.episode, &language.episodes}}) {
        for (const auto &phrase : all(kind.key)) {
            // Without its article, as a title is.
            Folded text = fold(phrase);
            dropLeading(text, language.article);
            if (phrase.contains('*'))
                *kind.patterns << compile(phrase, language);
            else if (kind.bare)
                kind.bare->insert(packed(text.text));
        }
        longest(*kind.patterns);
    }
    return language;
}

QStringList &spokenSections() {
    static QStringList sections;
    return sections;
}

// English and Italian are one, as they were always understood together.
const Language &language(const QString &code) {
    static QHash<QString, Language> built;
    auto found = built.find(code);
    if (found == built.end()) {
        const auto &all = Intents::phrases();
        found = built.insert(code, build(code.isEmpty() ? QList<QHash<QString, QStringList>>{all.value("en"), all.value("it")}
                                                         : QList<QHash<QString, QStringList>>{all.value(code)}));
    }
    return found.value();
}

// The user's first, then English and Italian (the empty code).
QStringList order() { return spokenSections() + QStringList{QString()}; }

// What the original has where the folded text has this stretch of it.
QString written(const QString &original, const Folded &text, qsizetype from, qsizetype length) {
    static const QString marks = " \t\n.,!?;:…。、，！？：；";
    qsizetype start = text.at[from], end = text.at[from + length - 1] + 1;
    qsizetype first = from - 1, next = from + length;
    while (first >= 0 && text.text[first] == ' ')
        --first;
    while (next < text.text.size() && text.text[next] == ' ')
        ++next;
    // With the signs that belong to it, like the ++ of C++.
    const qsizetype low = first >= 0 ? text.at[first] + 1 : 0;
    const qsizetype high = next < text.text.size() ? text.at[next] : original.size();
    while (start > low && !marks.contains(original[start - 1]))
        --start;
    while (end < high && !marks.contains(original[end]))
        ++end;
    return original.mid(start, end - start).trimmed();
}

QRegularExpressionMatch first(const QList<Pattern> &patterns, const QString &text) {
    for (const auto &pattern : patterns)
        if (const auto found = pattern.expression.match(text); found.hasMatch())
            return found;
    return {};
}

Intents::Result understand(const QString &code, const QString &sentence) {
    const Language &words = language(code);
    const Folded all = fold(sentence);
    const Folded said = command(all, words);
    const bool builtIn = code.isEmpty();
    if (const auto found = words.fixed.constFind(packed(said.text)); !said.text.isEmpty() && found != words.fixed.constEnd())
        return {found.value(), {}, 1};

    static const QRegularExpression signedNumber(R"([+−-]\s*\d)", QRegularExpression::UseUnicodePropertiesOption);
    if (const auto level = first(words.volume, said.text);
        level.hasMatch() && level.captured(1).toInt() <= 100 && !sentence.contains(signedNumber))
        return {Intents::Volume, QString::number(level.captured(1).toInt()), 1};

    // What is searched keeps its punctuation, accents, and "can you".
    Folded search = all;
    drop(search, words.polite, false);
    drop(search, words.asking, false, false);
    if (const auto found = first(words.youtube, search.text); found.hasMatch()) {
        qsizetype from = found.capturedStart(1), length = found.capturedLength(1);
        Folded query = search;
        query.keep(from, length);
        drop(query, words.polite, false);
        if (!query.text.isEmpty())
            return {Intents::YouTube, written(sentence, search, search.at.indexOf(query.at.first()),
                                              search.at.lastIndexOf(query.at.last()) - search.at.indexOf(query.at.first()) + 1), 1};
    }

    const auto argument = [&](const QRegularExpressionMatch &found) {
        qsizetype from = found.capturedStart(1), end = found.capturedEnd(1);
        while (from < end && said.text[from] == ' ')
            ++from;
        while (end > from && said.text[end - 1] == ' ')
            --end;
        // English and Italian hand on the name folded, its article too.
        if (builtIn)
            return said.text.mid(from, end - from);
        while (const qsizetype length = leading(said.text.left(end), from, words.article))
            from += length;
        return from < end ? written(sentence, said, from, end - from) : QString();
    };
    if (const auto found = first(words.resume, said.text); found.hasMatch()) {
        QString what = argument(found);
        const QString folded = fold(what).text + ' ';
        for (const auto &none : words.unnamed)
            if (folded.startsWith(none + ' '))
                what.clear();
        return {Intents::Resume, what, 1};
    }
    if (const auto found = first(words.open, said.text); found.hasMatch())
        if (const QString name = argument(found); !name.isEmpty())
            return {Intents::Open, name, 1};
    return {};
}

QStringList articles() {
    QStringList all;
    for (const auto &code : order())
        all += language(code).article;
    return all;
}

QString withoutArticle(QString text) {
    const QStringList words = articles();
    while (const qsizetype length = leading(text, 0, words))
        text.remove(0, length);
    return text;
}

// A name written in the script of the language spoken, as it usually is.
QString usualName(QString query) {
    for (const auto &code : spokenSections()) {
        for (const auto &[written, usual] : language(code).names) {
            const QString name = Intents::folded(usual);
            if (packed(query) == packed(written))
                return name;
            Folded text = fold(query);
            for (qsizetype from = 0; (from = text.text.indexOf(written, from)) >= 0; ++from) {
                const qsizetype after = from + written.size();
                if (spaceless(written[0]) || ((from == 0 || query[from - 1] == ' ') && (after == query.size() || query[after] == ' '))) {
                    query.replace(from, written.size(), name);
                    return query;
                }
            }
        }
    }
    return query;
}

QString wanted(const QString &name) {
    static const QRegularExpression qualifier(R"(^(?:app|game|gioco) )");
    return usualName(withoutArticle(withoutArticle(Intents::folded(name)).remove(qualifier)));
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

// `base` and what starts with it, `base` itself first. With `words`, the
// titles that have all of them instead.
QList<int> family(const QString &query, const QString &best, const QStringList &folded, bool words) {
    QList<int> exact, more;
    const QStringList each = query.split(' ', Qt::SkipEmptyParts);
    const auto has = [&](const QString &title) {
        const QStringList parts = title.split(' ');
        return !each.isEmpty() && std::all_of(each.cbegin(), each.cend(), [&](const QString &word) { return parts.contains(word); });
    };
    QString base = best == query || best.startsWith(query + ' ') ? query : best;
    if (words && !folded.contains(query)) {
        for (int i = 0; i < folded.size(); ++i)
            if (has(folded[i]))
                more << i;
    }
    if (more.isEmpty()) {
        for (int i = 0; i < folded.size(); ++i) {
            if (folded[i] == base)
                exact << i;
            else if (folded[i].startsWith(base + ' '))
                more << i;
        }
    }
    return (exact + more).mid(0, 12);
}
}

const QHash<QString, QHash<QString, QStringList>> &Intents::phrases() {
    static const auto all = [] {
        QHash<QString, QHash<QString, QStringList>> sections;
        QFile file(":/voice-commands.txt");
        if (!file.open(QIODevice::ReadOnly))
            qWarning("The voice commands are missing");
        QString code;
        while (!file.atEnd()) {
            const QString line = QString::fromUtf8(file.readLine()).trimmed();
            if (line.isEmpty() || line.startsWith('#'))
                continue;
            if (line.startsWith('[') && line.endsWith(']')) {
                code = line.mid(1, line.size() - 2);
                continue;
            }
            const qsizetype equals = line.indexOf('=');
            if (code.isEmpty() || equals < 0)
                continue;
            for (const auto &phrase : line.mid(equals + 1).split('|', Qt::SkipEmptyParts))
                if (!phrase.trimmed().isEmpty())
                    sections[code][line.left(equals).trimmed()] << phrase.trimmed();
        }
        return sections;
    }();
    return all;
}

QStringList Intents::languagesFor(const QString &heard, const QString &interfaceLanguage) {
    QString code = heard.section(',', 0, 0).section('-', 0, 0);
    if (code.isEmpty() || code == "auto")
        code = interfaceLanguage;
    const QString base = code.section('-', 0, 0);
    static const QHash<QString, QString> other{{"nb", "no"}, {"nn", "no"}, {"tl", "fil"}, {"iw", "he"}, {"in", "id"},
                                               {"es", "es-MX"}, {"yue", "zh"}};
    const QString known = other.value(base, base);
    // Portuguese and Chinese come in two, the interface's first.
    if (known == "pt")
        return interfaceLanguage == "pt" ? QStringList{"pt", "pt-BR"} : QStringList{"pt-BR", "pt"};
    if (known == "zh")
        return interfaceLanguage == "zh-TW" ? QStringList{"zh-TW", "zh-CN"} : QStringList{"zh-CN", "zh-TW"};
    if (known == "en" || known == "it" || !phrases().contains(known))
        return {};
    return {known};
}

void Intents::setLanguages(const QStringList &sections) { spokenSections() = sections; }

Intents::Result Intents::parse(const QString &sentence, bool english) {
    for (const auto &code : english ? QStringList{QString()} : order()) {
        const auto result = understand(code, sentence);
        if (result.action != Unknown)
            return result;
    }
    return {};
}

QString Intents::bare(const QString &sentence) {
    Folded text = fold(sentence);
    for (const auto &code : order())
        drop(text, language(code).polite + language(code).asking, true);
    return text.text;
}

Intents::Match Intents::match(const QString &name, const QStringList &candidates) {
    const QString query = wanted(name);
    Match best;
    if (query.isEmpty())
        return best;
    QStringList folded;
    for (const auto &candidate : candidates)
        folded << withoutArticle(Intents::folded(candidate));
    for (qsizetype i = 0; i < folded.size(); ++i) {
        const double score = similarity(query, folded[i]);
        if (score >= 0.72 && score > best.confidence)
            best = {int(i), score};
    }
    if (best.confidence == 1)
        return best;
    // "Netflix'i", "Netflixet": the name with a case ending.
    for (const auto &code : spokenSections()) {
        for (const auto &ending : language(code).endings) {
            if (!query.endsWith(ending))
                continue;
            const auto at = folded.indexOf(query.chopped(ending.size()).trimmed());
            if (at >= 0)
                return {int(at), 1};
        }
    }
    return best;
}

QList<int> Intents::choices(const QString &name, const QStringList &candidates) {
    const auto found = match(name, candidates);
    if (found.index < 0)
        return {};
    QStringList folded;
    for (const auto &candidate : candidates)
        folded << withoutArticle(Intents::folded(candidate));
    return family(wanted(name), folded[found.index], folded, false);
}

QList<int> Intents::titleChoices(const QString &name, const QStringList &titles) {
    const auto found = matchTitle(name, titles);
    if (found.index < 0)
        return {};
    QStringList folded;
    for (const auto &title : titles)
        folded << withoutArticle(Intents::folded(title));
    return family(wanted(name), folded[found.index], folded, true);
}

int Intents::pick(const QString &said, const QStringList &names) {
    int picked = -1;
    double best = 0;
    for (int i = 0; i < names.size(); ++i) {
        const double score = matchTitle(said, {names[i]}).confidence;
        if (score > best) {
            best = score;
            picked = i;
        } else if (score == best) {
            picked = -1;
        }
    }
    return picked;
}

Intents::Title Intents::title(const QString &spoken) {
    Title result;
    Folded text = fold(spoken);
    dropLeading(text, articles());
    const auto narrow = [&](const QRegularExpressionMatch &found) {
        text.keep(found.capturedStart(1), found.capturedLength(1));
    };
    for (const auto &code : order()) {
        if (const auto found = first(language(code).server, text.text); found.hasMatch()) {
            narrow(found);
            result.library = true;
            break;
        }
    }
    const auto named = [&] {
        using Part = std::tuple<QList<Pattern> Language::*, QSet<QString> Language::*, Title::Kind>;
        for (const auto &[patterns, bare, kind] : {Part{&Language::episode, &Language::episodes, Title::Series},
                                                   Part{&Language::series, &Language::serials, Title::Series},
                                                   Part{&Language::film, &Language::films, Title::Film}}) {
            for (const auto &code : order()) {
                const Language &words = language(code);
                if ((words.*bare).contains(packed(text.text))) {
                    text = {};
                } else if (const auto found = first(words.*patterns, text.text); found.hasMatch()) {
                    narrow(found);
                    if (const qsizetype length = leading(text.text + ' ', 0, words.of))
                        text.remove(0, qMin(length, text.text.size()));
                } else {
                    continue;
                }
                result.kind = kind;
                result.library = true;
                return;
            }
        }
    };
    named();
    dropLeading(text, articles());
    result.name = text.text;
    if (!text.text.isEmpty())
        result.said = written(spoken, text, 0, text.text.size());
    return result;
}

Intents::Match Intents::matchTitle(const QString &name, const QStringList &titles) {
    Match best = match(name, titles);
    const QString query = wanted(name);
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
