#include "lookup.h"

#include "assistant.h"

#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QProcess>
#include <QRegularExpression>
#include <QStringDecoder>
#include <QTimer>
#include <QUrlQuery>

#include <memory>

void Lookup::configure(const QString &searchUrl, const QString &language) {
    if (searchUrl != m_searchUrl)
        m_results.clear();
    m_searchUrl = searchUrl;
    m_language = language;
}

void Lookup::cancel() {
    ++m_turn;
    if (m_reply) {
        m_reply->disconnect(this);
        m_reply->abort();
        m_reply->deleteLater();
        m_reply = nullptr;
    }
}

void Lookup::fetch(const QNetworkRequest &request, qint64 most, std::function<void(int, const QByteArray &, const QByteArray &)> done) {
    cancel();
    m_reply = m_network.get(request);
    auto *reply = m_reply.data();
    auto finish = [this, reply, most, done] {
        if (m_reply != reply)
            return;
        m_reply = nullptr;
        reply->disconnect(this);
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QByteArray body = reply->read(most);
        const QByteArray type = reply->header(QNetworkRequest::ContentTypeHeader).toByteArray();
        if (!reply->isFinished())
            reply->abort();
        reply->deleteLater();
        done(status, body, type);
    };
    connect(reply, &QNetworkReply::finished, this, finish);
    // The start of a huge page says enough.
    connect(reply, &QNetworkReply::readyRead, this, [reply, most, finish] {
        if (reply->bytesAvailable() >= most)
            finish();
    });
    // Only the pages of the web are checked: the user's own server may well
    // be on the home network.
    if (request.attribute(QNetworkRequest::RedirectPolicyAttribute).toInt() == QNetworkRequest::UserVerifiedRedirectPolicy) {
        connect(reply, &QNetworkReply::redirected, this, [reply](const QUrl &url) {
            if (publicPage(url))
                emit reply->redirectAllowed();
            else
                reply->abort();
        });
    }
}

QString Lookup::searchAddress(const QString &typed) {
    // As an AI server's, without its path: SearXNG is often at the root.
    QUrl url(Assistant::address(typed));
    if (url.isEmpty())
        return {};
    const bool rootTyped = !QRegularExpression(R"(/v1/*$)").match(typed.trimmed()).hasMatch() && url.path() == "/v1";
    QString path = rootTyped ? QString() : url.path();
    static const QRegularExpression tail(R"((?:/search)?/*$)");
    url.setPath(path.remove(tail));
    return url.toString();
}

QUrl Lookup::searchQuery(const QString &server, const QString &words, const QString &language, const QString &category) {
    QUrl url(server + "/search");
    QUrlQuery query;
    // The query is encoded by hand: a + in it is a plus, not a space.
    query.addQueryItem("q", QString::fromLatin1(QUrl::toPercentEncoding(words)));
    query.addQueryItem("format", "json");
    if (!language.isEmpty())
        query.addQueryItem("language", language);
    if (!category.isEmpty())
        query.addQueryItem("categories", category);
    url.setQuery(query);
    return url;
}

QList<Lookup::Result> Lookup::parseResults(const QByteArray &json, QString *text) {
    const auto reply = QJsonDocument::fromJson(json).object();
    QList<Result> results;
    QString words;
    for (const auto &value : reply.value("answers").toArray()) {
        const QString answer = value.isObject() ? value.toObject().value("answer").toString() : value.toString();
        if (!answer.isEmpty())
            words += "Direct answer: " + answer.simplified().left(500) + "\n";
    }
    for (const auto &value : reply.value("infoboxes").toArray()) {
        const auto box = value.toObject();
        if (const QString content = box.value("content").toString().simplified(); !content.isEmpty())
            words += box.value("infobox").toString().simplified() + ": " + content.left(800) + "\n";
    }
    for (const auto &value : reply.value("results").toArray()) {
        const auto one = value.toObject();
        const Result result{one.value("title").toString().simplified().left(160), one.value("content").toString().simplified().left(500),
                            QUrl(one.value("url").toString())};
        if (result.title.isEmpty() || !publicPage(result.url))
            continue;
        results << result;
        const QString date = one.value("publishedDate").toString().left(10);
        // The address too: a page may link to it.
        words += QString("%1. %2%3\n%4\n%5\n").arg(results.size())
                     .arg(result.title, date.isEmpty() ? QString() : " (" + date + ")", result.url.toString(), result.text);
        if (results.size() == 7)
            break;
    }
    if (text)
        *text = words.trimmed();
    return results;
}

QString Lookup::searchProblem(int status, const QString &server, const QByteArray &body) {
    const QString host = QUrl(server).host();
    if (status == 0)
        return tr("Could not reach %1").arg(host);
    // SearXNG refuses the formats its settings.yml does not list.
    if (status == 403)
        return tr("%1 does not give JSON: add “json” to search.formats in its settings.yml").arg(host);
    if (status == 429)
        return tr("%1 limits requests: turn off its limiter, or allow this PC").arg(host);
    if (status < 200 || status >= 300)
        return tr("%1 answered with error %2").arg(host).arg(status);
    if (!QJsonDocument::fromJson(body).object().contains("results"))
        return tr("%1 does not look like SearXNG").arg(host);
    return {};
}

void Lookup::search(const QString &words, Done done) {
    QNetworkRequest request(searchQuery(m_searchUrl, words, m_language));
    request.setTransferTimeout(15000);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::SameOriginRedirectPolicy);
    fetch(request, 4 << 20, [this, done](int status, const QByteArray &body, const QByteArray &) {
        if (const QString problem = searchProblem(status, m_searchUrl, body); !problem.isEmpty()) {
            done({{}, problem});
            return;
        }
        QString text;
        m_results = parseResults(body, &text);
        done({text.isEmpty() ? QString("Nothing was found.") : text, {}});
    });
}

void Lookup::images(const QStringList &searches, Done done) {
    // One search after another, each the next step's.
    auto text = std::make_shared<QString>();
    auto step = std::make_shared<std::function<void(int)>>();
    std::weak_ptr<std::function<void(int)>> weak = step;
    *step = [this, searches, done, text, weak](int at) {
        if (at >= searches.size()) {
            done({text->isEmpty() ? QString("No pictures were found.") : text->trimmed(), {}});
            return;
        }
        QNetworkRequest request(searchQuery(m_searchUrl, searches[at], m_language, "images"));
        request.setTransferTimeout(15000);
        request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::SameOriginRedirectPolicy);
        fetch(request, 4 << 20, [this, searches, done, text, at, self = weak.lock()](int status, const QByteArray &body, const QByteArray &) {
            if (const QString problem = searchProblem(status, m_searchUrl, body); !problem.isEmpty()) {
                done({{}, problem});
                return;
            }
            const QStringList found = parseImages(body, 3);
            *text += QString("Pictures for \"%1\":\n").arg(searches[at]) + (found.isEmpty() ? QString("none\n") : found.join('\n') + '\n');
            (*self)(at + 1);
        });
    };
    (*step)(0);
}

QStringList Lookup::parseImages(const QByteArray &json, int most) {
    QStringList found;
    for (const auto &value : QJsonDocument::fromJson(json).object().value("results").toArray()) {
        const auto one = value.toObject();
        QString address = one.value("img_src").toString();
        if (address.startsWith("//"))
            address.prepend("https:");
        const QUrl url(address);
        if (!publicPage(url) || found.size() >= most)
            continue;
        found << url.toString() + " (" + one.value("title").toString().simplified().left(80) + ")";
    }
    return found;
}

void Lookup::trySearch(const QString &url) {
    m_searchState = url.isEmpty() ? QString() : "trying";
    emit searchStateChanged();
    if (url.isEmpty())
        return;
    QNetworkRequest request(searchQuery(url, "Linux", {}));
    request.setTransferTimeout(15000);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::SameOriginRedirectPolicy);
    auto *reply = m_network.get(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply, url] {
        reply->deleteLater();
        const QByteArray body = reply->readAll();
        QString problem = searchProblem(reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt(), url, body);
        // It answers, but every engine behind it is blocked or off.
        if (problem.isEmpty() && parseResults(body, nullptr).isEmpty())
            problem = tr("%1 answers, but finds nothing: check its engines").arg(QUrl(url).host());
        m_searchState = problem.isEmpty() ? "works" : problem;
        emit searchStateChanged();
    });
}

bool Lookup::publicPage(const QUrl &url) {
    if (url.scheme() != "http" && url.scheme() != "https")
        return false;
    const QString host = url.host().toLower();
    QHostAddress ip(host);
    if (!ip.isNull()) {
        // An IPv4 address may come dressed as IPv6. To Qt a private address
        // counts as global, and 100.64.0.0/10 (Tailscale) as not private.
        bool mapped = false;
        if (const quint32 v4 = ip.toIPv4Address(&mapped); mapped)
            ip = QHostAddress(v4);
        return ip.isGlobal() && !ip.isPrivateUse() && !ip.isInSubnet(QHostAddress("100.64.0.0"), 10);
    }
    if (!host.contains('.'))
        return false;
    for (const auto &end : {".local", ".lan", ".home", ".internal", ".localhost", ".home.arpa"})
        if (host.endsWith(QLatin1String(end)))
            return false;
    return true;
}

QString Lookup::pageText(const QByteArray &html, const QByteArray &contentType) {
    QString page;
    static const QRegularExpression charset("charset=\"?([\\w-]+)", QRegularExpression::CaseInsensitiveOption);
    const auto named = charset.match(QString::fromLatin1(contentType));
    QStringDecoder decoder = named.hasMatch() ? QStringDecoder(named.captured(1).toLatin1().constData()) : QStringDecoder::decoderForHtml(html);
    page = decoder.isValid() ? QString(decoder(html)) : QString::fromUtf8(html);
    if (!contentType.isEmpty() && !contentType.contains("html"))
        return page.simplified().left(7000);

    // What the page is about, without its menus, when it marks it.
    for (const auto &tag : {"article", "main"}) {
        const auto from = page.indexOf(QString("<") + tag, 0, Qt::CaseInsensitive);
        const auto to = page.lastIndexOf(QString("</") + tag, -1, Qt::CaseInsensitive);
        if (from >= 0 && to - from > 1500) {
            page = page.mid(from, to - from);
            break;
        }
    }
    static const QStringList hidden{"script", "style", "noscript", "svg", "nav", "header", "footer", "aside", "form", "template", "iframe", "head"};
    static const QStringList blocks{"p", "br", "div", "li", "tr", "h1", "h2", "h3", "h4", "section", "table"};
    QString text;
    for (qsizetype at = 0; at < page.size();) {
        const auto open = page.indexOf('<', at);
        if (open < 0) {
            text += QStringView(page).mid(at);
            break;
        }
        text += QStringView(page).mid(at, open - at);
        if (page.mid(open, 4) == "<!--") {
            const auto end = page.indexOf("-->", open);
            at = end < 0 ? page.size() : end + 3;
            continue;
        }
        const auto close = page.indexOf('>', open);
        if (close < 0)
            break;
        auto end = open + 1;
        while (end < close && page.at(end).isLetterOrNumber())
            ++end;
        const QString tag = page.mid(open + 1, end - open - 1).toLower();
        at = close + 1;
        if (hidden.contains(tag) && page.at(close - 1) != '/') {
            const auto over = page.indexOf("</" + tag, at, Qt::CaseInsensitive);
            // One left open would swallow the rest of the page.
            if (over >= 0) {
                const auto last = page.indexOf('>', over);
                at = last < 0 ? page.size() : last + 1;
            }
        }
        text += blocks.contains(tag) || page.at(open + 1) == '/' ? QChar('\n') : QChar(' ');
    }
    static const QHash<QString, QString> names{{"amp", "&"}, {"lt", "<"}, {"gt", ">"}, {"quot", "\""}, {"apos", "'"}, {"nbsp", " "},
        {"agrave", "à"}, {"egrave", "è"}, {"eacute", "é"}, {"igrave", "ì"}, {"ograve", "ò"}, {"ugrave", "ù"}, {"euro", "€"},
        {"rsquo", "’"}, {"lsquo", "‘"}, {"rdquo", "”"}, {"ldquo", "“"}, {"ndash", "–"}, {"mdash", "—"}, {"hellip", "…"}, {"deg", "°"}};
    static const QRegularExpression entity("&(#x?[0-9a-fA-F]+|[a-zA-Z]+);");
    QString plain;
    qsizetype last = 0;
    for (auto it = entity.globalMatch(text); it.hasNext();) {
        const auto match = it.next();
        const QString name = match.captured(1);
        plain += QStringView(text).mid(last, match.capturedStart() - last);
        last = match.capturedEnd();
        if (name.startsWith('#')) {
            const uint code = name.startsWith("#x") ? name.mid(2).toUInt(nullptr, 16) : name.mid(1).toUInt();
            if (code > 0 && code <= 0x10ffff) {
                const char32_t one = code;
                plain += QString::fromUcs4(&one, 1);
            }
        } else {
            plain += names.value(name);
        }
    }
    plain += QStringView(text).mid(last);
    QStringList lines;
    qsizetype size = 0;
    for (const auto &line : plain.split('\n')) {
        const QString words = line.simplified();
        if (words.size() < 3)
            continue;
        lines << words;
        size += words.size();
        if (size > 7000)
            break;
    }
    return lines.join('\n').left(7000);
}

void Lookup::read(int number, Done done) {
    if (number < 1 || number > m_results.size()) {
        done({"There is no result with that number.", {}});
        return;
    }
    QNetworkRequest request(m_results.at(number - 1).url);
    request.setTransferTimeout(12000);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::UserVerifiedRedirectPolicy);
    request.setHeader(QNetworkRequest::UserAgentHeader, "Mozilla/5.0 (X11; Linux x86_64)");
    request.setRawHeader("Accept", "text/html,text/plain;q=0.8");
    fetch(request, 2 << 20, [done](int status, const QByteArray &body, const QByteArray &type) {
        const bool words = type.isEmpty() || type.contains("html") || type.contains("text/plain");
        const QString text = status >= 200 && status < 300 && words ? pageText(body, type) : QString();
        done({text.isEmpty() ? QString("That page could not be read.") : text, {}});
    });
}

QString Lookup::parseWeather(const QByteArray &json, const QString &place) {
    const auto reply = QJsonDocument::fromJson(json).object();
    const auto now = reply.value("current_condition").toArray().at(0).toObject();
    if (now.isEmpty())
        return {};
    auto said = [](const QJsonObject &hour) {
        return hour.value("weatherDesc").toArray().at(0).toObject().value("value").toString().trimmed();
    };
    auto field = [](const QJsonObject &object, const char *key) { return object.value(QLatin1String(key)).toString(); };
    QString text = QString("Weather in %1. Now: %2, %3 °C, feels like %4 °C, humidity %5%, wind %6 km/h.\n")
                       .arg(place, said(now), field(now, "temp_C"), field(now, "FeelsLikeC"), field(now, "humidity"), field(now, "windspeedKmph"));
    for (const auto &value : reply.value("weather").toArray()) {
        const auto day = value.toObject();
        text += QString("%1: %2 to %3 °C, sunrise %4, sunset %5.").arg(field(day, "date"), field(day, "mintempC"), field(day, "maxtempC"),
            field(day.value("astronomy").toArray().at(0).toObject(), "sunrise"), field(day.value("astronomy").toArray().at(0).toObject(), "sunset"));
        for (const auto &one : day.value("hourly").toArray()) {
            const auto hour = one.toObject();
            const int at = field(hour, "time").toInt() / 100;
            if (at >= 6) // the night before says little about a day
                text += QString(" %1:00 %2, %3 °C, rain %4%;").arg(at).arg(said(hour), field(hour, "tempC"), field(hour, "chanceofrain"));
        }
        text += '\n';
    }
    return text.trimmed();
}

void Lookup::weather(const QString &place, Done done) {
    if (!place.isEmpty()) {
        fetchWeather(place, done);
        return;
    }
    // Where the user is, as Omarchy knows it.
    cancel();
    auto *process = new QProcess(this);
    const int turn = m_turn;
    auto finish = [this, process, turn, done](const QString &found) {
        process->disconnect(this);
        process->deleteLater();
        if (turn != m_turn)
            return;
        if (found.isEmpty())
            done({"The user's place is not known: ask for the city.", {}});
        else
            fetchWeather(found, done);
    };
    connect(process, &QProcess::finished, this, [process, finish] { finish(QString::fromUtf8(process->readAllStandardOutput()).simplified()); });
    connect(process, &QProcess::errorOccurred, this, [finish](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart)
            finish({});
    });
    QTimer::singleShot(8000, process, [process] { process->kill(); });
    process->start("omarchy-weather-location", QStringList());
}

void Lookup::fetchWeather(const QString &place, Done done) {
    QUrl url("https://wttr.in/");
    url.setPath("/" + QString(place).remove('/').remove('?').left(80));
    url.setQuery("format=j1");
    QNetworkRequest request(url);
    request.setTransferTimeout(12000);
    fetch(request, 1 << 20, [place, done](int status, const QByteArray &body, const QByteArray &) {
        const QString text = status == 200 ? parseWeather(body, place) : QString();
        done({text.isEmpty() ? QString("The weather for that place is not available right now.") : text, {}});
    });
}
