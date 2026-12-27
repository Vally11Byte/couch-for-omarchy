#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLocalServer>
#include <QSignalSpy>
#include <QScopeGuard>
#include <QBuffer>
#include <QImage>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QTcpServer>
#include <QTcpSocket>
#include <QtTest>
#include <linux/input.h>
#include <utility>

#include "apps.h"
#include "drives.h"
#include "gamepad.h"
#include "filebrowser.h"
#include "rows.h"
#include "watching/items.h"
#include "watching/jellyfin.h"
#include "watching/kodi.h"
#include "watching/watching.h"
#include "intents.h"
#include "backend.h"
#include "voice.h"
#include "sounds.h"
#include "speaker.h"
#include "assistant.h"
#include "lookup.h"
#include "controls.h"
#include "pointer.h"
#include "typer.h"
#include "system.h"
#include "webprofile.h"
#include "hyprland.h"
#include "omarchysetup.h"
#include "jobs.h"
#include "terminal.h"
#include "updater.h"
#include "theme.h"
#include "tiles.h"
#include "tv/lg.h"
#include "tv/roku.h"
#include "tv/samsung.h"
#include "tv/cec.h"
#include "tv/tvcontrol.h"
#include "tv/androidtv.h"
#include "session.h"
#include <QSslCertificate>
#include "translator.h"

class CouchTests : public QObject {
    Q_OBJECT

private slots:
    // Every string the code translates is in en.json, Italian has them all,
    // and no catalog keeps a string the code dropped, loses a placeholder,
    // or misses a plural form its language needs. tools/i18n-sync fixes the
    // first and the third.
    void catalogsMatchTheSources()
    {
        const QDir root(QStringLiteral(SRCDIR "/../src"));
        // Ordinary literals: moc misreads raw strings holding a lone quote.
        const QString text = "\"((?:[^\"\\\\]|\\\\.)*)\"";
        const QRegularExpression call("\\b(?:qsTr|tr|QT_TR_NOOP)\\(\\s*" + text
                                      + "|\\b(?:QT_TRANSLATE_NOOP|translate|qsTranslate)\\(\\s*\"[^\"]*\"\\s*,\\s*" + text);
        QSet<QString> found;
        QDirIterator files(root.path(), {"*.qml", "*.cpp", "*.h"}, QDir::Files, QDirIterator::Subdirectories);
        while (files.hasNext()) {
            QFile file(files.next());
            QVERIFY(file.open(QIODevice::ReadOnly));
            QStringList lines;
            for (const QString &line : QString::fromUtf8(file.readAll()).split('\n')) {
                const QString start = line.trimmed();
                if (!start.startsWith("//") && !start.startsWith("*") && !start.startsWith("/*"))
                    lines << line;
            }
            auto matches = call.globalMatch(lines.join('\n'));
            while (matches.hasNext()) {
                const auto match = matches.next();
                const QString literal = match.captured(1).isNull() ? match.captured(2) : match.captured(1);
                found << QJsonDocument::fromJson(("[\"" + literal + "\"]").toUtf8()).array().at(0).toString();
            }
        }
        QVERIFY(found.size() > 100);
        auto load = [&](const QString &name) {
            QFile file(root.filePath("i18n/" + name));
            return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject();
        };
        const QJsonObject english = load("en.json");
        const QStringList keys = english.keys();
        const QSet<QString> listed(keys.begin(), keys.end());
        QCOMPARE(listed.size(), found.size());
        for (const QString &string : std::as_const(found))
            QVERIFY2(listed.contains(string), qPrintable("en.json lacks: " + string));
        const QRegularExpression placeholder("%(?:L?[0-9]+|n)");
        auto placeholders = [&](const QString &string) {
            QStringList all;
            auto matches = placeholder.globalMatch(string);
            while (matches.hasNext())
                all << matches.next().captured(0);
            all.sort();
            return all;
        };
        const QStringList catalogs = QDir(root.filePath("i18n")).entryList({"*.json"});
        QVERIFY(catalogs.contains("it.json"));
        for (const QString &name : catalogs) {
            if (name == "en.json")
                continue;
            const QString language = name.chopped(5);
            const QJsonObject catalog = load(name);
            QVERIFY2(!catalog.isEmpty(), qPrintable(name + " does not read"));
            if (language == "it")
                QCOMPARE(catalog.size(), english.size());
            // The forms this language's counts fall in.
            QSet<QString> forms{"other"};
            for (long long n : {0LL, 1LL, 2LL, 3LL, 5LL, 11LL, 21LL, 22LL, 25LL, 101LL, 102LL, 111LL, 1000000LL})
                forms << Translator::pluralCategory(language, n);
            for (auto it = catalog.begin(); it != catalog.end(); ++it) {
                const QString where = name + ": " + it.key();
                QVERIFY2(listed.contains(it.key()), qPrintable(where + " is no longer in the code"));
                const QStringList wanted = placeholders(it.key());
                if (english.value(it.key()).isObject()) {
                    QVERIFY2(it.value().isObject(), qPrintable(where + " needs plural forms"));
                    const QJsonObject plural = it.value().toObject();
                    for (const QString &form : std::as_const(forms))
                        QVERIFY2(plural.contains(form), qPrintable(where + " lacks the form " + form));
                    for (const auto &value : plural)
                        QVERIFY2(value.isString(), qPrintable(where + " has a form that is not text"));
                } else {
                    QVERIFY2(it.value().isString(), qPrintable(where + " is not text"));
                    QVERIFY2(placeholders(it.value().toString()) == wanted, qPrintable(where + " changes its placeholders"));
                }
            }
        }
    }

    // The real Couch, offscreen in an empty home with a few tiles: each run
    // presses its way to a screen, saves a picture, and quits. Any QML
    // warning on the way, or a failed start, fails the test. Couch is never
    // shown on a desktop from here: no Hyprland, no session bus of the user's.
    void realWindowStartsCleanly()
    {
        QTemporaryDir root;
        // Home, moving between rows, help, the add page, the quick panel,
        // a tile's menu, the first run, typing Jellyfin's address
        // and leaving it, which has to give the arrows back to the home,
        // a search that opens what it finds, the library, and connecting a
        // server from the first run.
        const QStringList runs{"", "Down,Down,Up,Right", "Menu", "X", "Up,Accept", "Options", "Setup,Accept,Accept",
                               "Watching,Accept,Accept,Accept",
                               "Watching,Accept,Accept,Accept,Back,Back,Back,Back",
                               "Search,Down,Down,Right,Accept,Menu,Accept",
                               "Films,Up,Accept,R1,Down,Accept,Back",
                               "Setup,Accept,Accept,Accept,Accept,Accept,Up,Accept,Down,Accept,Accept"};
        QList<QProcess *> processes;
        for (const QString &presses : runs) {
            // A home and a runtime folder each: Couch is one per session,
            // and a second one hands over to the first and quits.
            const QString home = root.filePath(QString::number(processes.size()));
            QVERIFY(QDir(home).mkpath(".config/couch"));
            QFile tiles(home + "/.config/couch/tiles.json");
            QVERIFY(tiles.open(QIODevice::WriteOnly));
            // The tour would take the presses for itself.
            tiles.write("{\"setupAsked\": true, \"tourDone\": true, \"tiles\": ["
                        "{\"name\": \"Wikipedia\", \"url\": \"https://www.wikipedia.org\", \"row\": \"apps\"},"
                        "{\"name\": \"Terminal\", \"action\": \"terminal\", \"row\": \"apps\"},"
                        "{\"name\": \"A game\", \"command\": \"true\", \"row\": \"games\"}]}");
            tiles.close();
            auto *process = new QProcess(this);
            QProcessEnvironment environment;
            environment.insert("PATH", qEnvironmentVariable("PATH"));
            environment.insert("HOME", home);
            environment.insert("LANG", "C.UTF-8");
            environment.insert("XDG_RUNTIME_DIR", home);
            environment.insert("QT_QPA_PLATFORM", "offscreen");
            environment.insert("QT_FORCE_STDERR_LOGGING", "1");
            environment.insert("COUCH_GRAB", home + "/picture.png");
            environment.insert("COUCH_GRAB_PRESS", presses);
            process->setProcessEnvironment(environment);
            process->setProcessChannelMode(QProcess::MergedChannels);
            process->start(COUCH_BINARY, {});
            processes << process;
        }
        for (int i = 0; i < processes.size(); ++i) {
            QProcess *process = processes.at(i);
            const QString run = "[" + runs.at(i) + "] ";
            QVERIFY2(process->waitForFinished(60000), qPrintable(run + "did not quit"));
            const QString output = QString::fromUtf8(process->readAll());
            QVERIFY2(process->exitStatus() == QProcess::NormalExit && process->exitCode() == 0, qPrintable(run + output));
            QVERIFY2(QFileInfo(root.filePath(QString::number(i) + "/picture.png")).size() > 0, qPrintable(run + "saved no picture"));
            for (const QString &line : output.split('\n'))
                QVERIFY2(!line.contains("qrc:/") && !line.contains("QML"), qPrintable(run + line));
        }
    }

    void lgRegistration()
    {
        const QJsonObject fresh = LgTv::registration({});
        QCOMPARE(fresh.value("type").toString(), QString("register"));
        QCOMPARE(fresh.value("id").toString(), QString("register_0"));
        const QJsonObject payload = fresh.value("payload").toObject();
        QCOMPARE(payload.value("pairingType").toString(), QString("PROMPT"));
        QCOMPARE(payload.value("forcePairing"), QJsonValue(false));
        QVERIFY(!payload.contains("client-key"));
        const QJsonObject manifest = payload.value("manifest").toObject();
        QCOMPARE(manifest.value("manifestVersion").toInt(), 1);
        QVERIFY(manifest.value("permissions").toArray().contains(QJsonValue("CONTROL_AUDIO")));
        QVERIFY(manifest.value("signed").toObject().value("permissions").toArray()
                    .contains(QJsonValue("CONTROL_MOUSE_AND_KEYBOARD")));

        const auto response = QJsonDocument::fromJson(R"({
            "type":"registered", "id":"register_0", "payload":{"client-key":"saved-key"}
        })").object();
        const QString key = LgTv::registrationKey(response);
        QCOMPARE(key, QString("saved-key"));
        QCOMPARE(LgTv::registration(key).value("payload").toObject().value("client-key").toString(), key);
        QVERIFY(LgTv::registrationKey(QJsonDocument::fromJson(R"({
            "type":"response", "id":"register_0", "payload":{"pairingType":"PROMPT","client-key":"ignored"}
        })").object()).isEmpty());
        QVERIFY(LgTv::registrationKey(QJsonDocument::fromJson(R"({
            "type":"registered", "id":"register_0", "payload":{}
        })").object()).isEmpty());
    }

    void lgLaunchPoints()
    {
        const auto payload = QJsonDocument::fromJson(
            "{\"launchPoints\":["
            "{\"id\":\"example.app\",\"title\":\"Example\",\"icon\":\"https://example.invalid/icon.png\"},"
            "{\"title\":\"Missing ID\"}]}").object();
        const QVariantList apps = LgTv::parseApps(payload);
        QCOMPARE(apps.size(), 1);
        QCOMPARE(apps.first().toMap(), (QVariantMap{{"id", "example.app"}, {"name", "Example"},
                                                    {"icon", "https://example.invalid/icon.png"}}));
    }

    void rokuAppsXml()
    {
        const QUrl base("http://192.0.2.1:8060");
        const QVariantList apps = RokuTv::parseApps(R"(<apps>
            <app id="12" type="appl">News &amp; Weather</app>
            <app>No ID</app><extension><app id="hidden">Hidden</app></extension>
            <app id="tv/input">TV</app>
        </apps>)", base);
        QCOMPARE(apps.size(), 2);
        QCOMPARE(apps.first().toMap(), (QVariantMap{{"id", "12"}, {"name", "News & Weather"},
                                                    {"icon", "http://192.0.2.1:8060/query/icon/12"}}));
        QCOMPARE(apps.last().toMap().value("icon").toString(), QString("http://192.0.2.1:8060/query/icon/tv%2Finput"));
        QVERIFY(RokuTv::parseApps("<apps><app id='12'>Truncated</app>", base).isEmpty());
    }

    void rokuDeviceMac()
    {
        QCOMPARE(RokuTv::deviceMac(R"(<device-info>
            <wifi-mac> AA:BB:CC:DD:EE:01 </wifi-mac><ethernet-mac>aa:bb:cc:dd:ee:02</ethernet-mac>
            <network-type>wifi</network-type>
        </device-info>)"), QString("aa:bb:cc:dd:ee:01"));
        QCOMPARE(RokuTv::deviceMac(R"(<device-info>
            <wifi-mac>aa:bb:cc:dd:ee:01</wifi-mac><ethernet-mac>aa:bb:cc:dd:ee:02</ethernet-mac>
            <network-type>ethernet</network-type>
        </device-info>)"), QString("aa:bb:cc:dd:ee:02"));
        QCOMPARE(RokuTv::deviceMac(R"(<device-info>
            <wifi-mac>00:00:00:00:00:00</wifi-mac><ethernet-mac>aa:bb:cc:dd:ee:02</ethernet-mac>
        </device-info>)"), QString("aa:bb:cc:dd:ee:02"));
        QVERIFY(RokuTv::deviceMac("<device-info><wifi-mac>aa:bb:cc:dd:ee:01</wifi-mac>").isEmpty());
        QVERIFY(RokuTv::deviceMac("<device-info><wifi-mac>invalid</wifi-mac></device-info>").isEmpty());
    }

    void customRowsRoundTrip()
    {
        const QByteArray config = R"({
            "rows":[{"id":"family","title":"Kids","hidden":true,"icon":"kids"},{"id":"games","icon":"rm -rf"},{"id":"family"}],
            "tiles":[{"name":"Kodi","command":"kodi","row":"family"},
                     {"name":"Moonlight","command":"moonlight","row":"missing"},
                     {"name":"YouTube","action":"browser"}]
        })";
        const auto array = QJsonDocument::fromJson(config).object().value("rows").toArray();
        const auto rows = Tiles::parseRows(array);
        QStringList ids;
        for (const auto &row : rows)
            ids.append(row.id);
        QCOMPARE(ids, (QStringList{"family", "games", "running", "watching", "library-films", "library-series", "drives", "apps"}));
        QCOMPARE(rows.first().title, QString("Kids"));
        QVERIFY(rows.first().hidden);
        // A row's glyph is one of the known names, or none.
        QCOMPARE(rows.first().icon, QString("kids"));
        QVERIFY(rows.at(1).icon.isEmpty());
        for (const auto &name : Tiles::rowIcons())
            QVERIFY2(!Theme::glyphFor(name).isEmpty(), qPrintable(name));
        const auto serialized = Tiles::serializeRows(rows);
        QCOMPARE(Tiles::serializeRows(Tiles::parseRows(serialized)), serialized);
        const auto tiles = Tiles::parse(config);
        QCOMPARE(tiles.at(0).row, QString("family"));
        QCOMPARE(tiles.at(1).row, QString("apps"));
        QCOMPARE(Tiles::resolveRow("family", Tiles::parseRows({})), QString("apps"));
        // A tile never lands in a row Couch fills by itself.
        for (const QString &automatic : Tiles::automaticRows())
            QCOMPARE(Tiles::resolveRow(automatic, Tiles::parseRows({})), QString("apps"));
    }

    void editingRowsPreservesOtherConfig()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QString path = directory.filePath("tiles.json");
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(R"({
            "rows":[{"id":"family"}],
            "tiles":[{"name":"Kodi","command":"kodi","row":"family","extra":42}],
            "watching":{"kodi":{"enabled":true}}, "unknown":true
        })");
        file.close();
        Rows rows(path);
        QVERIFY(!rows.edit("delete", "games"));
        QVERIFY(rows.edit("delete", "family"));
        QVERIFY(file.open(QIODevice::ReadOnly));
        const auto saved = QJsonDocument::fromJson(file.readAll()).object();
        QCOMPARE(saved.value("tiles").toArray().at(0).toObject().value("row").toString(), QString("apps"));
        QCOMPARE(saved.value("tiles").toArray().at(0).toObject().value("extra").toInt(), 42);
        QVERIFY(saved.value("watching").toObject().value("kodi").toObject().value("enabled").toBool());
        QVERIFY(saved.value("unknown").toBool());
        const auto merged = QJsonDocument::fromJson(Tiles::merge(QJsonDocument(saved).toJson(), Tiles::defaults(), {})).object();
        QCOMPARE(merged.value("rows"), saved.value("rows"));
        QCOMPARE(merged.value("watching"), saved.value("watching"));
    }

    void jellyfinAuthorization()
    {
        // Signing in has no token yet; after it, the token is in this header.
        QVERIFY(!Jellyfin::authorization({}).contains("Token"));
        const QByteArray signedIn = Jellyfin::authorization("abc123");
        QVERIFY(signedIn.startsWith("MediaBrowser Client=\"Couch\", "));
        QVERIFY(signedIn.endsWith(", Token=\"abc123\""));
    }

    void resumeProviders()
    {
        const auto jellyfin = WatchItems::jellyfin(QJsonDocument::fromJson(R"({
            "Items":[{"Id":"abc","Name":"Home","SeriesName":"The Show","ParentIndexNumber":2,
                      "IndexNumber":5,"RunTimeTicks":24000000000,"ImageTags":{"Primary":"tag"},
                      "UserData":{"PlaybackPositionTicks":1250000000,"LastPlayedDate":"2025-10-18T21:15:00Z"}},
                     {"Id":"new","UserData":{"PlaybackPositionTicks":0}}]
        })").object(), QUrl("https://example.invalid/media"));
        QCOMPARE(jellyfin.size(), 1);
        QCOMPARE(jellyfin.first().provider, QString("jellyfin"));
        QCOMPARE(jellyfin.first().position, 125.0);
        QCOMPARE(jellyfin.first().duration, 2400.0);
        QCOMPARE(jellyfin.first().title, QString("The Show"));
        QCOMPARE(jellyfin.first().subtitle, QString("S2 E5 · Home"));
        QCOMPARE(jellyfin.first().episode, QString("S2 E5"));
        QCOMPARE(jellyfin.first().art.path(), QString("/media/Items/abc/Images/Primary"));

        const auto response = QJsonDocument::fromJson(R"({
            "result":{"episodes":[{"episodeid":54,"label":"Pilot","showtitle":"Show","season":1,"episode":1,
                                   "resume":{"position":201.5,"total":1200},"lastplayed":"2025-10-19T20:00:00Z"}],
                      "movies":[{"movieid":80,"label":"A film","resume":{"position":4,"total":90},
                                 "lastplayed":"2025-10-17 20:00:00"},
                                {"movieid":2,"label":"Finished","resume":{"position":0,"total":90}}]}
        })").object();
        const auto episodes = WatchItems::kodi(response, true);
        const auto movies = WatchItems::kodi(response, false);
        QCOMPARE(episodes.size(), 1);
        QCOMPARE(movies.size(), 1);
        QCOMPARE(episodes.first().id, QString("episode:54"));
        QCOMPARE(episodes.first().position, 201.5);
        QCOMPARE(episodes.first().subtitle, QString("S1 E1 · Pilot"));
        QCOMPARE(movies.first().id, QString("movie:80"));
        QCOMPARE(movies.first().episode, QString());
        QVERIFY(movies.first().lastPlayed.isValid());
        const auto combined = WatchItems::sorted(jellyfin + movies + episodes);
        QCOMPARE(combined.at(0).id, episodes.first().id);
        QCOMPARE(combined.at(1).id, jellyfin.first().id);
        QCOMPARE(combined.at(2).id, movies.first().id);
    }

    void kodiIsPausedAndGoesOn()
    {
        // A Kodi with the film 7 open, or with nothing.
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        bool playing = true;
        QStringList asked;
        connect(&server, &QTcpServer::newConnection, &server, [&] {
            auto *socket = server.nextPendingConnection();
            auto data = std::make_shared<QByteArray>();
            connect(socket, &QTcpSocket::readyRead, socket, [&, socket, data] {
                *data += socket->readAll();
                const auto call = QJsonDocument::fromJson(data->mid(data->indexOf("\r\n\r\n") + 4)).object();
                if (call.isEmpty())
                    return;
                data->clear();
                const QString method = call.value("method").toString();
                const auto params = call.value("params").toObject();
                QJsonValue result("OK");
                if (method == "JSONRPC.Ping")
                    result = "pong";
                else if (method == "Player.GetActivePlayers")
                    result = playing ? QJsonArray{QJsonObject{{"playerid", 1}, {"type", "video"}}} : QJsonArray();
                else if (method == "Player.GetItem")
                    result = QJsonObject{{"item", QJsonObject{{"id", 7}, {"type", "movie"}}}};
                else
                    asked << method + (params.contains("play") ? params.value("play").toBool() ? " on" : " off" : "");
                const auto body = QJsonDocument(QJsonObject{{"id", 1}, {"jsonrpc", "2.0"}, {"result", result}}).toJson();
                socket->write("HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nConnection: close\r\nContent-Length: "
                              + QByteArray::number(body.size()) + "\r\n\r\n" + body);
                socket->disconnectFromHost();
            });
        });
        Kodi kodi;
        QStringList failures;
        kodi.failure = [&](const QString &message) { failures << message; };
        kodi.configure({{"enabled", true}, {"url", QString("http://127.0.0.1:%1/jsonrpc").arg(server.serverPort())}});
        const auto media = [&](const QString &method) {
            std::optional<bool> done;
            kodi.media(method, [&](bool ok) { done = ok; });
            return QTest::qWaitFor([&] { return done.has_value(); }, 3000) && *done;
        };
        QVERIFY(media("Pause"));
        QVERIFY(media("Play"));
        QVERIFY(media("Stop"));
        QCOMPARE(asked, (QStringList{"Player.PlayPause off", "Player.PlayPause on", "Player.Stop"}));

        // The film it holds goes on; another one, or none open, is opened.
        WatchItem film;
        const auto play = [&](const QString &id) {
            asked.clear();
            film.id = id;
            kodi.play(film);
            return QTest::qWaitFor([&] { return !asked.isEmpty(); }, 3000) ? asked.first() : QString();
        };
        QCOMPARE(play("movie:7"), QString("Player.PlayPause on"));
        QCOMPARE(play("movie:8"), QString("Player.Open"));
        QCOMPARE(play("episode:7"), QString("Player.Open"));
        film.fromStart = true;
        QCOMPARE(play("movie:7"), QString("Player.Open"));
        film.fromStart = false;
        playing = false;
        QCOMPARE(play("movie:7"), QString("Player.Open"));
        for (const auto &[id, call] : {std::pair{"movie:7", "VideoLibrary.SetMovieDetails"}, std::pair{"episode:7", "VideoLibrary.SetEpisodeDetails"}}) {
            asked.clear();
            film.id = id;
            std::optional<bool> marked;
            kodi.setWatched(film, true, [&](bool ok) { marked = ok; });
            QTRY_VERIFY(marked.has_value());
            QVERIFY(*marked);
            QCOMPARE(asked, QStringList{call});
        }
        QVERIFY(!media("Pause"));
        QCOMPARE(failures, QStringList());
    }

    void askingForAFilm()
    {
        const auto asked = [](const QString &sentence) {
            const auto intent = Intents::parse(sentence);
            return intent.action == Intents::Open ? Intents::title(intent.argument) : Intents::Title();
        };
        for (const char *sentence : {"Mettimi il film di Minecraft", "metti il film Minecraft", "Fammi vedere il film di Minecraft.",
                                     "voglio guardare il film di Minecraft", "Play the Minecraft movie", "watch the movie Minecraft"}) {
            const auto title = asked(sentence);
            QVERIFY2(title.name == "minecraft" && title.kind == Intents::Title::Film && title.library, sentence);
        }
        const auto series = asked("mettimi la prossima puntata di Breaking Bad");
        QCOMPARE(series.name, QString("breaking bad"));
        QCOMPARE(series.kind, Intents::Title::Series);
        QCOMPARE(asked("metti la serie Breaking Bad").name, QString("breaking bad"));
        QCOMPARE(asked("metti Inception su Jellyfin").name, QString("inception"));
        QVERIFY(asked("metti Inception su Jellyfin").library);
        // Just a name may be an app; no name at all is for the assistant.
        QCOMPARE(asked("Mettimi Netflix").name, QString("netflix"));
        QVERIFY(!asked("Mettimi Netflix").library);
        QVERIFY(asked("metti un film").name.isEmpty());

        // Going on with something, by its name or without one.
        const auto resumes = [](const QString &sentence) {
            const auto intent = Intents::parse(sentence);
            return intent.action == Intents::Resume ? "resume " + Intents::title(intent.argument).name : QString();
        };
        QCOMPARE(resumes("Riprendi Breaking Bad"), QString("resume breaking bad"));
        QCOMPARE(resumes("continua a guardare la serie Breaking Bad"), QString("resume breaking bad"));
        for (const char *sentence : {"Riprendi il film", "continua a guardare", "riprendi quello che stavo guardando", "keep watching",
                                     "resume what I was watching", "riprendi da dove eravamo rimasti"})
            QCOMPARE(resumes(sentence), QString("resume "));
        QCOMPARE(Intents::parse("riprendi").action, Intents::Play);
        QCOMPARE(Intents::parse("continua").action, Intents::Play);

        // A kind of film.
        const QStringList genres{"Azione", "Commedia", "Horror"};
        QCOMPARE(asked("metti un film horror").name, QString("horror"));
        QCOMPARE(asked("metti un film d'azione").name, QString("azione"));
        QCOMPARE(Watching::genreIn(genres, "horror"), QString("Horror"));
        QCOMPARE(Watching::genreIn(genres, "comm"), QString("Commedia"));
        QCOMPARE(Watching::genreIn(genres, "co"), QString());
        QCOMPARE(Watching::genreIn(genres, "minecraft"), QString());

        const QStringList titles{"Inception", "Un film Minecraft", "Il Signore degli Anelli - La Compagnia dell'Anello", "The Matrix"};
        QCOMPARE(Intents::matchTitle("minecraft", titles).index, 1);
        QVERIFY(Intents::matchTitle("minecraft", titles).confidence > 0.85);
        QCOMPARE(Intents::matchTitle("signore degli anelli", titles).index, 2);
        QCOMPARE(Intents::matchTitle("incepton", titles).index, 0);
        QCOMPARE(Intents::matchTitle("matrix", titles).index, 3);
        QCOMPARE(Intents::matchTitle("porta", titles).index, -1);
    }

    void anOpenPlayerIsKnown()
    {
        const QString address = QString("http:/") + "/tv.invalid/jellyfin/Videos/f1/stream?static=true&PlaySessionId=abc";
        QCOMPARE(Jellyfin::playing("command:\"mpv\" \"--start=0.000\" \"--\" \"" + address + "\""), QString("f1"));
        // A game with the film's name, or a video from the files, is not it.
        QVERIFY(Jellyfin::playing("steam:377160").isEmpty());
        QVERIFY(Jellyfin::playing("command:\"mpv\" \"--\" \"/home/me/Videos/f1/stream.mkv\"").isEmpty());
    }

    void aLibraryInOrder()
    {
        const auto film = [](const QString &title, int day, const QStringList &genres) {
            WatchItem item;
            item.title = title;
            item.added = QDateTime(QDate(2026, 1, day), QTime(12, 0));
            item.genres = genres;
            return item;
        };
        const WatchProvider::Items films{film("The Matrix", 3, {"Action"}), film("Alien 10", 1, {"Horror"}), film("Il Gladiatore", 4, {"Action", "Drama"}),
                                         film("alien 2", 2, {"horror"}), film("Èra glaciale", 5, {})};
        const auto titles = [&](bool byName, const QString &genre) {
            QStringList names;
            for (const auto &item : WatchItems::arranged(films, byName, genre))
                names << item.title;
            return names;
        };
        QCOMPARE(titles(false, {}), (QStringList{"Èra glaciale", "Il Gladiatore", "The Matrix", "alien 2", "Alien 10"}));
        QCOMPARE(titles(true, {}), (QStringList{"alien 2", "Alien 10", "Èra glaciale", "Il Gladiatore", "The Matrix"}));
        QCOMPARE(titles(true, "Horror"), (QStringList{"alien 2", "Alien 10"}));
        QCOMPARE(titles(true, "Western"), QStringList());
    }

    void libraryItems()
    {
        const auto films = WatchItems::jellyfin(QJsonDocument::fromJson(R"({"Items":[
            {"Id":"f","Name":"A film","Type":"Movie","RunTimeTicks":60000000000,"DateCreated":"2026-01-02T00:00:00Z",
             "ImageTags":{"Primary":"tag"},"UserData":{"PlaybackPositionTicks":0,"Played":true}},
            {"Id":"gone","Name":"No file","Type":"Movie","LocationType":"Virtual"}]})").object(),
            QUrl("https://example.invalid"), WatchItems::All);
        QCOMPARE(films.size(), 1);
        QCOMPARE(films.first().type, WatchItem::Film);
        QVERIFY(films.first().watched);
        QCOMPARE(films.first().art.toString(), QString("https://example.invalid/Items/f/Images/Primary?maxHeight=720"));

        // moc loses its way at a // in here, so the address is put in after.
        const auto kodi = QJsonDocument::fromJson(QByteArray(R"({"result":{
            "movies":[{"movieid":3,"label":"Other","runtime":5400,"playcount":1,"dateadded":"2026-03-01 10:00:00",
                       "resume":{"position":0,"total":0},"art":{"thumb":"SITE/t","poster":"SITE/p"}}],
            "tvshows":[{"tvshowid":7,"label":"Show","playcount":0,"dateadded":"2026-02-01 10:00:00","art":{"poster":"SITE/s"}}]}})").replace("SITE", "https://x.invalid")).object();
        const auto others = WatchItems::kodi(kodi, false, {}, WatchItems::All);
        QCOMPARE(others.size(), 1);
        QCOMPARE(others.first().duration, 5400.0);
        QCOMPARE(others.first().art.toString(), QString("https://x.invalid/p"));
        const auto series = WatchItems::kodiSeries(kodi);
        QCOMPARE(series.first().id, QString("tvshow:7"));
        QCOMPARE(series.first().type, WatchItem::Series);

        // Two servers together: the newest first, whichever has it.
        const auto both = WatchItems::newest({films, others});
        QCOMPARE(both.first().title, QString("Other"));
        QCOMPARE(both.last().title, QString("A film"));
    }

    void theNextEpisode()
    {
        const auto episode = [](int season, int number, bool watched = false, double position = 0, const QString &played = {}) {
            WatchItem item;
            item.type = WatchItem::Episode;
            item.id = QString("%1x%2").arg(season).arg(number);
            item.series = "show";
            item.season = season;
            item.number = number;
            item.watched = watched;
            item.position = position;
            item.lastPlayed = QDateTime::fromString(played, Qt::ISODate);
            return item;
        };
        const auto next = [](const WatchProvider::Items &items) { const auto one = WatchItems::nextEpisode(items); return one ? one->id : QString(); };
        QCOMPARE(next({}), QString());
        // Never begun: the first one, not a special, in whatever order they come.
        QCOMPARE(next({episode(0, 1), episode(1, 2), episode(1, 1)}), QString("1x1"));
        QCOMPARE(next({episode(0, 1)}), QString("0x1"));
        // Over to the next season.
        QCOMPARE(next({episode(1, 1, true), episode(1, 2, true), episode(2, 1)}), QString("2x1"));
        // Left halfway.
        QCOMPARE(next({episode(1, 1, true, 0, "2026-01-01T00:00:00Z"), episode(1, 2, false, 300, "2026-01-02T00:00:00Z"), episode(1, 3)}), QString("1x2"));
        // Seen again from an earlier one: it goes on from there, past the seen.
        QCOMPARE(next({episode(1, 1, true, 0, "2026-03-01T00:00:00Z"), episode(1, 2, true, 0, "2026-01-02T00:00:00Z"), episode(1, 3)}), QString("1x3"));
        // One skipped comes back at the end, and a series all seen starts over.
        QCOMPARE(next({episode(1, 1), episode(1, 2, true)}), QString("1x1"));
        QCOMPARE(next({episode(1, 1, true), episode(1, 2, true)}), QString("1x1"));

        // A series left halfway does not show its next episode as well.
        auto other = episode(1, 4);
        other.series = "other";
        const auto shown = WatchItems::withNext({episode(1, 2, false, 300)}, {episode(1, 3), other});
        QCOMPARE(shown.size(), 2);
        QCOMPARE(shown.last().series, QString("other"));
        // Without a date it goes after what has one.
        const auto sorted = WatchItems::sorted({other, episode(1, 2, false, 300, "2026-01-02T00:00:00Z")});
        QCOMPARE(sorted.last().series, QString("other"));
    }

    void subtitlesInFilesOfTheirOwn()
    {
        const auto commands = WatchItems::subtitleCommands(QJsonDocument::fromJson(R"({"Id":"film","MediaSources":[{"Id":"src","DefaultSubtitleStreamIndex":0,
            "MediaStreams":[{"Type":"Subtitle","Index":0,"Codec":"subrip","IsExternal":true,"IsTextSubtitleStream":true,"DisplayTitle":"Italian","Language":"ita"},
                            {"Type":"Subtitle","Index":1,"Codec":"ass","IsExternal":true,"IsTextSubtitleStream":true},
                            {"Type":"Subtitle","Index":2,"Codec":"PGSSUB","IsExternal":true,"IsTextSubtitleStream":false},
                            {"Type":"Video","Index":3},
                            {"Type":"Subtitle","Index":4,"Codec":"subrip","IsExternal":false,"IsTextSubtitleStream":true}]}]})").object(),
            QUrl("http://example.invalid/media"));
        QCOMPARE(commands.size(), 2);
        QCOMPARE(commands.first(), (QJsonArray{"sub-add", "http://example.invalid/media/Videos/film/src/Subtitles/0/0/Stream.srt", "select", "Italian", "ita"}));
        QCOMPARE(commands.last().at(2).toString(), QString("auto"));
        QVERIFY(commands.last().at(1).toString().endsWith("/1/0/Stream.ass"));
        QVERIFY(WatchItems::subtitleCommands({}, QUrl("http://example.invalid")).isEmpty());
    }

    void kodiPicturesAreToldByTheirData()
    {
        QImage image(4, 6, QImage::Format_RGB32);
        image.fill(Qt::red);
        for (const char *format : {"PNG", "JPG"}) {
            QByteArray data;
            QBuffer buffer(&data);
            QVERIFY(buffer.open(QIODevice::WriteOnly) && image.save(&buffer, format));
            QVERIFY(Kodi::isPicture(data));
        }
        QVERIFY(!Kodi::isPicture("<html><body>Not found</body></html>"));
        QVERIFY(!Kodi::isPicture({}));
    }

    void kodiLibraryWhileClosed()
    {
        QTemporaryDir folder;
        {
            auto database = QSqlDatabase::addDatabase("QSQLITE", "kodi-test");
            database.setDatabaseName(folder.filePath("MyVideos131.db"));
            QVERIFY(database.open());
            for (const char *statement : {
                     "CREATE TABLE files(idFile INTEGER PRIMARY KEY, playCount INTEGER, lastPlayed TEXT, dateAdded TEXT)",
                     "CREATE TABLE bookmark(idFile INTEGER, timeInSeconds DOUBLE, totalTimeInSeconds DOUBLE, type INTEGER)",
                     "CREATE TABLE art(media_id INTEGER, media_type TEXT, type TEXT, url TEXT)",
                     "CREATE TABLE movie(idMovie INTEGER, idFile INTEGER, c00 TEXT)",
                     "CREATE TABLE genre(genre_id INTEGER, name TEXT)",
                     "CREATE TABLE genre_link(genre_id INTEGER, media_id INTEGER, media_type TEXT)",
                     "INSERT INTO genre VALUES (1,'Horror'),(2,'Drama'),(3,'Unused')",
                     "INSERT INTO genre_link VALUES (1,2,'movie'),(1,9,'tvshow'),(2,1,'movie')",
                     "CREATE TABLE tvshow(idShow INTEGER, c00 TEXT)",
                     "CREATE TABLE episode(idEpisode INTEGER, idFile INTEGER, c00 TEXT, c12 TEXT, c13 TEXT, idShow INTEGER)",
                     "INSERT INTO files VALUES (1,NULL,'2026-01-05 20:00:00','2026-01-01 10:00:00'),(2,1,NULL,'2026-02-01 10:00:00'),"
                     "(3,1,'2026-01-06 20:00:00','2026-01-03 10:00:00'),(4,NULL,NULL,'2026-01-04 10:00:00')",
                     "INSERT INTO bookmark VALUES (1,600,5400,1)",
                     "INSERT INTO art VALUES (2,'movie','thumb','https://x.invalid/t'),(2,'movie','poster','https://x.invalid/p')",
                     "INSERT INTO movie VALUES (1,1,'Halfway'),(2,2,'Newest')",
                     "INSERT INTO tvshow VALUES (9,'Show')",
                     "ALTER TABLE movie ADD COLUMN c01 TEXT DEFAULT 'What it is about'",
                     "INSERT INTO episode VALUES (31,3,'Pilot','1','1',9),(32,4,'Second','1','2',9)"}) {
                QSqlQuery query(database);
                QVERIFY2(query.exec(statement), statement);
            }
        }
        QSqlDatabase::removeDatabase("kodi-test");
        const auto shelves = Kodi::localShelves(folder.path());
        QVERIFY(shelves.watching && shelves.films && shelves.series);
        QCOMPARE(shelves.watching->size(), 2);
        QCOMPARE(shelves.watching->first().title, QString("Halfway"));
        QCOMPARE(shelves.watching->last().id, QString("episode:32"));
        QCOMPARE(shelves.films->size(), 2);
        QCOMPARE(shelves.films->first().title, QString("Newest"));
        QCOMPARE(shelves.films->first().art.toString(), QString("https://x.invalid/p"));
        QCOMPARE(shelves.series->first().id, QString("tvshow:9"));
        QVERIFY(!shelves.series->first().watched);
        QCOMPARE(Kodi::localEpisodes(folder.path(), 9)->size(), 2);
        QVERIFY(!Kodi::localShelves(folder.filePath("none")).films);

        const auto search = [&](const QString &words) {
            QStringList titles;
            for (const auto &item : Kodi::localSearch(folder.path(), words).value_or(WatchProvider::Items()))
                titles << item.title;
            return titles;
        };
        QCOMPARE(search("new"), QStringList{"Newest"});
        QCOMPARE(search("sho"), QStringList{"Show"});
        QCOMPARE(search("%"), QStringList());
        QCOMPARE(search("it's"), QStringList());
        const auto films = Kodi::localLibrary(folder.path(), false);
        QVERIFY(films && !films->isEmpty());
        QCOMPARE(films->first().title, QString("Newest"));
        QCOMPARE(films->first().genres, QStringList{"Horror"});
        const auto series = Kodi::localLibrary(folder.path(), true);
        QVERIFY(series);
        QCOMPARE(series->first().genres, QStringList{"Horror"});
        QCOMPARE(Kodi::localDetails(folder.path(), films->first()).plot, QString("What it is about"));
        QCOMPARE(Kodi::localGenres(folder.path()), (QStringList{"Drama", "Horror"}));
        const auto horror = Kodi::localSearch(folder.path(), "Horror", WatchProvider::Genre);
        QVERIFY(horror);
        QCOMPARE(horror->size(), 2);
        QCOMPARE(horror->first().title, QString("Newest"));
        QCOMPARE(horror->last().title, QString("Show"));
    }

    void fileBrowserSortKindsAndCache()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        QVERIFY(QDir(directory.path()).mkdir("Z folder"));
        for (const QString name : {"B.mp4", "a.JPG", "C.flac", ".secret.png", "d.txt"}) {
            QFile file(directory.filePath(name));
            QVERIFY(file.open(QIODevice::WriteOnly));
        }
        const auto entries = FileBrowser::entries(directory.path());
        const QStringList kinds{"folder", "image", "video", "audio", "other"};
        QCOMPARE(entries.size(), kinds.size());
        for (qsizetype i = 0; i < entries.size(); ++i)
            QCOMPARE(entries.at(i).toMap().value("kind").toString(), kinds.at(i));
        QFile video(directory.filePath("B.mp4"));
        const QString oldCache = FileBrowser::thumbnailPath(QFileInfo(video), directory.path());
        QVERIFY(oldCache.startsWith(directory.path() + '/'));
        QVERIFY(oldCache.endsWith(".jpg"));
        QCOMPARE(FileBrowser::thumbnailPath(QFileInfo(video), directory.path()), oldCache);
        QVERIFY(video.open(QIODevice::WriteOnly));
        QCOMPARE(video.write("new content"), 11);
        video.close();
        QVERIFY(FileBrowser::thumbnailPath(QFileInfo(video), directory.path()) != oldCache);
    }

    void voiceIntents_data()
    {
        QTest::addColumn<QString>("sentence");
        QTest::addColumn<int>("action");
        QTest::addColumn<QString>("argument");
        const auto add = [](const char *label, const char *sentence, Intents::Action action,
                            const char *argument = "") {
            QTest::newRow(label) << QString::fromUtf8(sentence) << int(action) << QString::fromUtf8(argument);
        };
        add("open-italian", "Puoi aprì l’app Netflix, per favore?", Intents::Open, "l app netflix");
        add("open-english", "Can you OPEN the Spotify, please?", Intents::Open, "the spotify");
        add("metti", "metti YouTube", Intents::Open, "youtube");
        add("avvia", "avvia Moonlight", Intents::Open, "moonlight");
        add("game", "play Cyberpunk", Intents::Open, "cyberpunk");
        add("search-italian", "Cerca città e caffè su YouTube, per favore", Intents::YouTube, "città e caffè");
        add("search-english", "Can you search C++ & cats on YouTube please?", Intents::YouTube, "C++ & cats");
        add("search-site-first", "Cerca su YouTube come si fa il pane.", Intents::YouTube, "come si fa il pane");
        add("search-site-first-polite", "Puoi cercarmi? Cerca", Intents::Unknown);
        add("search-site-first-english", "Search on YouTube for C++ talks, please.", Intents::YouTube, "C++ talks");
        add("search-for", "search for cats on YouTube", Intents::YouTube, "cats");
        add("search-you-tube", "cerca gatti buffi su You Tube", Intents::YouTube, "gatti buffi");
        add("search-tv", "Cerca gatti su YouTube TV", Intents::YouTube, "gatti");
        add("search-metti", "Metti Vasco Rossi su YouTube.", Intents::YouTube, "Vasco Rossi");
        add("search-play", "play lofi on YouTube", Intents::YouTube, "lofi");
        add("search-other-site", "search cats on example.com", Intents::Unknown);
        add("search-empty", "search on YouTube", Intents::Unknown);
        add("absolute-volume", "Volume 30 percento", Intents::Volume, "30");
        add("zero-volume", "Volume 0", Intents::Volume, "0");
        add("volume-max", "Volume 100", Intents::Volume, "100");
        add("volume-too-high", "volume 101", Intents::Unknown);
        add("volume-negative", "volume -30", Intents::Unknown);
        add("louder-italian", "Alza il volume", Intents::Louder);
        add("louder-english", "volume up", Intents::Louder);
        add("louder-as-in-the-help", "Louder", Intents::Louder);
        add("quieter-italian", "abbassa il volume", Intents::Quieter);
        add("quieter-english", "volume down", Intents::Quieter);
        add("mute-italian", "muto", Intents::Mute);
        add("mute-english", "mute", Intents::Mute);
        add("unmute-italian", "togli il muto", Intents::Unmute);
        add("unmute-english", "unmute", Intents::Unmute);
        add("home-italian", "torna alla home", Intents::Home);
        add("home-english", "home", Intents::Home);
        add("close-italian", "chiudi", Intents::Close);
        add("close-english", "close", Intents::Close);
        add("desktop", "desktop", Intents::Desktop);
        add("pause-italian", "pausa", Intents::Pause);
        add("pause-english", "pause", Intents::Pause);
        add("play-italian", "riprendi", Intents::Play);
        add("play-english", "play", Intents::Play);
        add("shutdown-italian", "spegni", Intents::Shutdown);
        add("shutdown-english", "shut down", Intents::Shutdown);
        add("restart-italian", "riavvia", Intents::Restart);
        add("restart-english", "restart", Intents::Restart);
        add("sleep-italian", "sospendi", Intents::Sleep);
        add("sleep-english", "sleep", Intents::Sleep);
        add("yes-italian", "Sì.", Intents::Yes);
        add("yes-english", "yes", Intents::Yes);
        add("help-italian", "Cosa posso dire?", Intents::Help);
        add("help-word", "aiuto", Intents::Help);
        add("help-english", "what can I say", Intents::Help);
        add("no-combined-confirmation", "shut down yes", Intents::Unknown);
        add("no-negated-power", "don't shut down", Intents::Unknown);
        add("unknown", "What's the weather?", Intents::Unknown);
        add("empty", "please", Intents::Unknown);
    }

    void voiceIntents()
    {
        QFETCH(QString, sentence);
        QFETCH(int, action);
        QFETCH(QString, argument);
        const auto result = Intents::parse(sentence);
        QCOMPARE(int(result.action), action);
        QCOMPARE(result.argument, argument);
        QCOMPARE(result.confidence, action == Intents::Unknown ? 0.0 : 1.0);
    }

    void voiceMatchesNames()
    {
        QCOMPARE(Intents::match("the nétflx", {"Spotify", "Netflix"}).index, 1);
        QCOMPARE(Intents::match("cyberpunk", {"Cyberpunk 2077"}).index, 0);
        QCOMPARE(Intents::match("youtube", {"You Tube", "YouTube", "YouTube"}).index, 1);
        QCOMPARE(Intents::match("kodi", {"Kodi", "Kodi"}).index, 0);
        QCOMPARE(Intents::match("weather", {"Netflix", "Steam"}).index, -1);
        QCOMPARE(Intents::match("the", {"Netflix"}).index, -1);
        QCOMPARE(Intents::match("", {"Netflix"}).index, -1);
    }

    void everyLanguageHasEveryCommand()
    {
        const auto &sections = Intents::phrases();
        const auto catalogs = QDir(QStringLiteral(SRCDIR "/../src/i18n")).entryList({"*.json"});
        QCOMPARE(catalogs.size(), 50);
        QCOMPARE(sections.size(), catalogs.size());
        for (const QString &name : catalogs) {
            const auto section = sections.value(name.chopped(5));
            for (const char *key : {"home", "close", "desktop", "pause", "play", "resume", "mute", "unmute", "louder",
                                    "quieter", "volume", "youtube", "open", "shutdown", "restart", "sleep", "yes", "no",
                                    "help", "film", "series", "episode", "polite"})
                QVERIFY2(!section.value(key).isEmpty(), qPrintable(name + " lacks " + key));
            // Resume with a name and without.
            const auto resume = section.value("resume");
            QVERIFY2(resume.filter("*").size() && resume.filter("*").size() < resume.size(), qPrintable(name + ": resume"));
        }
    }

    void noPhraseMeansTwoThings()
    {
        const auto &sections = Intents::phrases();
        const QStringList actions{"home", "close", "desktop", "pause", "play", "resume", "mute", "unmute", "louder",
                                  "quieter", "volume", "youtube", "open", "shutdown", "restart", "sleep", "yes", "no", "help"};
        for (auto section = sections.begin(); section != sections.end(); ++section) {
            QHash<QString, QString> meanings;
            for (const auto &action : actions) {
                for (QString phrase : section->value(action)) {
                    const QString key = Intents::folded(phrase.replace('*', " qqstar ").replace('#', " qqhash ")).remove(' ');
                    const QString other = meanings.value(key, action);
                    QVERIFY2(other == action, qPrintable(section.key() + ": " + phrase + " is " + other + " and " + action));
                    meanings.insert(key, action);
                }
            }
        }
    }

    void everyPhraseIsUnderstood()
    {
        const auto reset = qScopeGuard([] { Intents::setLanguages({}); });
        const QHash<QString, Intents::Action> actions{
            {"home", Intents::Home}, {"close", Intents::Close}, {"desktop", Intents::Desktop}, {"pause", Intents::Pause},
            {"play", Intents::Play}, {"resume", Intents::Resume}, {"mute", Intents::Mute}, {"unmute", Intents::Unmute},
            {"louder", Intents::Louder}, {"quieter", Intents::Quieter}, {"volume", Intents::Volume},
            {"youtube", Intents::YouTube}, {"open", Intents::Open}, {"shutdown", Intents::Shutdown},
            {"restart", Intents::Restart}, {"sleep", Intents::Sleep}, {"yes", Intents::Yes}, {"no", Intents::No},
            {"help", Intents::Help}};
        const auto &sections = Intents::phrases();
        QStringList wrong;
        for (auto section = sections.begin(); section != sections.end(); ++section) {
            const QString code = section.key();
            Intents::setLanguages(Intents::languagesFor(code, code));
            for (auto action = actions.begin(); action != actions.end(); ++action) {
                for (const QString &phrase : section->value(action.key())) {
                    const QString sentence = QString(phrase).replace('*', "Netflix").replace('#', "30");
                    const auto result = Intents::parse(sentence);
                    const QString argument = Intents::folded(result.argument);
                    const bool named = phrase.contains('*');
                    const bool right = result.action == action.value()
                        && (action.value() == Intents::Volume ? argument == "30"
                            : named ? argument == "netflix" : argument.isEmpty());
                    if (!right)
                        wrong << QString("%1 %2: %3 -> %4 '%5'").arg(code, action.key(), sentence).arg(result.action).arg(result.argument);
                }
            }
            for (const auto &[key, kind] : {std::pair{"film", Intents::Title::Film}, std::pair{"series", Intents::Title::Series},
                                            std::pair{"episode", Intents::Title::Series}}) {
                for (const QString &phrase : section->value(key)) {
                    const auto title = Intents::title(QString(phrase).replace('*', "Dune"));
                    if (title.kind != kind || !title.library || title.name != (phrase.contains('*') ? "dune" : ""))
                        wrong << QString("%1 %2: %3 -> %4 '%5'").arg(code, key, phrase).arg(title.kind).arg(title.name);
                }
            }
        }
        QVERIFY2(wrong.isEmpty(), qPrintable('\n' + wrong.join('\n')));
    }

    // What the help says can be said, in every language.
    void helpExamplesAreUnderstood()
    {
        const auto reset = qScopeGuard([] { Intents::setLanguages({}); });
        const QList<std::pair<QString, QList<Intents::Action>>> examples{
            {"“Open Netflix”, “Play Cyberpunk”", {Intents::Open, Intents::Open}},
            {"“Search cats on YouTube”", {Intents::YouTube}},
            {"“Volume 30”, “Louder”, “Mute”", {Intents::Volume, Intents::Louder, Intents::Mute}},
            {"“Pause”, “Play”, “Close”", {Intents::Pause, Intents::Play, Intents::Close}},
            {"“Home”, “Desktop”", {Intents::Home, Intents::Desktop}},
            {"“Shut down”, “Restart”, “Sleep”: say “yes” or press A to confirm",
             {Intents::Shutdown, Intents::Restart, Intents::Sleep, Intents::Yes}},
            {"“Help”: this page", {Intents::Help}},
            {"Hold R3 (push the right stick in), say a command such as “open YouTube”, then let go. Try it.", {Intents::Open}},
            {"Press the remote's microphone key, or hold V on Home, and say a command such as “open YouTube”.", {Intents::Open}}};
        // Each language quotes in its own way.
        const QRegularExpression quoted("(?|[“„«»”「『]\\s*(.+?)\\s*[”“»«」』]|(?<![\\p{L}])‘(.+?)’(?![\\p{L}])"
                                        "|(?<![\\p{L}])\"(.+?)\")",
                                        QRegularExpression::UseUnicodePropertiesOption);
        QStringList wrong;
        for (const QString &name : QDir(QStringLiteral(SRCDIR "/../src/i18n")).entryList({"*.json"})) {
            QFile file(QStringLiteral(SRCDIR "/../src/i18n/") + name);
            QVERIFY(file.open(QIODevice::ReadOnly));
            const QJsonObject catalog = QJsonDocument::fromJson(file.readAll()).object();
            const QString code = name.chopped(5);
            Intents::setLanguages(Intents::languagesFor(code, code));
            for (const auto &[english, actions] : examples) {
                const QString text = catalog.value(english).toString();
                if (text.isEmpty())
                    continue;
                auto found = quoted.globalMatch(text);
                for (int i = 0; i < actions.size(); ++i) {
                    const QString said = found.hasNext() ? found.next().captured(1) : QString();
                    if (Intents::parse(said).action != actions[i])
                        wrong << code + ": " + said + " (" + QString::number(actions[i]) + ") " + text;
                }
            }
        }
        QVERIFY2(wrong.isEmpty(), qPrintable('\n' + wrong.join('\n')));
    }

    void sentencesInOtherLanguages_data()
    {
        QTest::addColumn<QString>("language");
        QTest::addColumn<QString>("sentence");
        QTest::addColumn<int>("action");
        QTest::addColumn<QString>("argument");
        const auto add = [](const char *language, const char *sentence, Intents::Action action, const char *argument = "") {
            QTest::newRow((QByteArray(language) + ' ' + sentence).constData())
                << QString(language) << QString::fromUtf8(sentence) << int(action) << QString::fromUtf8(argument);
        };
        add("de", "Öffne bitte Netflix.", Intents::Open, "Netflix");
        add("de", "Mach die Lautstärke auf 30", Intents::Unknown);
        add("de", "Stell die Lautstärke auf 30.", Intents::Volume, "30");
        add("de", "Kannst du nach Katzenvideos auf YouTube suchen", Intents::Unknown);
        add("de", "Such auf YouTube nach Katzenvideos!", Intents::YouTube, "Katzenvideos");
        add("de", "Spiel Stranger Things ab", Intents::Open, "Stranger Things");
        add("de", "Fahr den Computer herunter", Intents::Shutdown);
        add("es-MX", "Abre Netflix, por favor", Intents::Open, "Netflix");
        add("es-MX", "Súbele al volumen", Intents::Louder);
        add("es-MX", "Busca recetas de pan en YouTube.", Intents::YouTube, "recetas de pan");
        add("es-MX", "Pon la película de Dune", Intents::Open, "película de Dune");
        add("tr", "Netflix'i aç", Intents::Open, "Netflix'i");
        add("tr", "YouTube'da kedi videoları ara", Intents::YouTube, "kedi videoları");
        add("tr", "Sesi 40 yap", Intents::Volume, "40");
        add("ru", "Открой Нетфликс, пожалуйста", Intents::Open, "Нетфликс");
        add("ru", "Найди смешных котиков на Ютубе", Intents::YouTube, "смешных котиков");
        add("ru", "Сделай погромче", Intents::Unknown);
        add("ru", "Сделай громче.", Intents::Louder);
        add("ar", "افتح نتفليكس", Intents::Open, "نتفليكس");
        add("ar", "ارفع الصوت", Intents::Louder);
        add("ar", "ابحث عن وصفات الخبز في يوتيوب", Intents::YouTube, "وصفات الخبز");
        add("hi", "नेटफ्लिक्स खोलो", Intents::Open, "नेटफ्लिक्स");
        add("hi", "आवाज़ कम करो", Intents::Quieter);
        add("hi", "वॉल्यूम ५० करो", Intents::Volume, "50");
        add("ja", "ネットフリックスを開いて。", Intents::Open, "ネットフリックス");
        add("ja", "YouTube で猫の動画を検索して", Intents::YouTube, "猫の動画");
        add("ja", "音量を30にしてください", Intents::Volume, "30");
        add("ja", "一時停止", Intents::Pause);
        add("ko", "넷플릭스 열어 줘", Intents::Open, "넷플릭스");
        add("ko", "유튜브에서 고양이 영상 검색해 줘", Intents::YouTube, "고양이 영상");
        add("ko", "소리 줄여", Intents::Quieter);
        add("zh-CN", "请打开Netflix。", Intents::Open, "Netflix");
        add("zh-CN", "在YouTube上搜索猫咪视频", Intents::YouTube, "猫咪视频");
        add("zh-CN", "音量调到30", Intents::Volume, "30");
        add("zh-CN", "关机", Intents::Shutdown);
        // English and Italian with another language spoken.
        add("de", "open Netflix", Intents::Open, "netflix");
        add("de", "abbassa il volume", Intents::Quieter);
        add("ja", "search cats on YouTube", Intents::YouTube, "cats");
    }

    void sentencesInOtherLanguages()
    {
        QFETCH(QString, language);
        QFETCH(QString, sentence);
        QFETCH(int, action);
        QFETCH(QString, argument);
        const auto reset = qScopeGuard([] { Intents::setLanguages({}); });
        Intents::setLanguages(Intents::languagesFor(language, "en"));
        const auto result = Intents::parse(sentence);
        QCOMPARE(int(result.action), action);
        QCOMPARE(result.argument, argument);
    }

    void namesInOtherScripts()
    {
        const auto reset = qScopeGuard([] { Intents::setLanguages({}); });
        const QStringList apps{"Netflix", "Steam", "YouTube", "YouTube TV", "Kodi"};
        for (const auto &[language, said, index] : {std::tuple{"ru", "Нетфликс", 0}, std::tuple{"ja", "ネットフリックス", 0},
                                                    std::tuple{"ko", "넷플릭스", 0}, std::tuple{"ru", "ютуб тв", 3},
                                                    std::tuple{"tr", "Netflix'i", 0}, std::tuple{"tr", "Steam'i", 1},
                                                    std::tuple{"tr", "Kodi'yi", 4}, std::tuple{"hu", "Netflixet", 0}}) {
            Intents::setLanguages(Intents::languagesFor(language, "en"));
            QCOMPARE(Intents::match(QString::fromUtf8(said), apps).index, index);
        }
        QCOMPARE(Intents::languagesFor("auto", "de"), QStringList{"de"});
        QCOMPARE(Intents::languagesFor("", "pt-BR"), (QStringList{"pt-BR", "pt"}));
        QCOMPARE(Intents::languagesFor("pt", "pt"), (QStringList{"pt", "pt-BR"}));
        QCOMPARE(Intents::languagesFor("zh", "zh-TW"), (QStringList{"zh-TW", "zh-CN"}));
        QCOMPARE(Intents::languagesFor("es,en", "en"), QStringList{"es-MX"});
        QCOMPARE(Intents::languagesFor("en-US", "de"), QStringList());
        QCOMPARE(Intents::languagesFor("it", "de"), QStringList());
        // The AI model's commands are English, whatever is spoken.
        Intents::setLanguages({"de"});
        QCOMPARE(Intents::parse("Netflix starten").action, Intents::Open);
        QCOMPARE(Intents::parse("Netflix starten", true).action, Intents::Unknown);
    }

    void aNameMayMeanSeveralThings()
    {
        using List = QList<int>;
        const QStringList apps{"YouTube TV", "Netflix", "YouTube", "Fallout 3", "Fallout 4", "You Tube Kids"};
        QCOMPARE(Intents::choices("youtube", apps), (List{2, 0}));
        QCOMPARE(Intents::choices("youtube tv", apps), List{0});
        QCOMPARE(Intents::choices("fallout", apps), (List{3, 4}));
        QCOMPARE(Intents::choices("yutube", apps), (List{2, 0}));
        QCOMPARE(Intents::choices("netflix", apps), List{1});
        QCOMPARE(Intents::choices("weather", apps), List{});
        QStringList many;
        for (int i = 0; i < 20; ++i)
            many << QString("Halo %1").arg(i);
        QCOMPARE(Intents::choices("halo 1", many), List{1});
        many.fill("Doom");
        QCOMPARE(Intents::choices("doom", many).size(), 12);

        const QStringList titles{"Il Signore degli Anelli - La Compagnia dell'Anello", "Il Signore degli Anelli - Le due torri",
                                 "The Matrix", "Il Signore degli Anelli - Il ritorno del re", "Matrix Reloaded",
                                 "Inside the Matrix"};
        QCOMPARE(Intents::titleChoices("signore degli anelli", titles), (List{0, 1, 3}));
        QCOMPARE(Intents::titleChoices("le due torri", titles), List{1});
        QCOMPARE(Intents::titleChoices("matrix", titles), (List{2, 4}));

        const QStringList offered{"Fallout 3", "Fallout 4"};
        QCOMPARE(Intents::pick("fallout 4", offered), 1);
        QCOMPARE(Intents::pick("fallout", offered), -1);
        QCOMPARE(Intents::pick("youtube", {"YouTube", "YouTube TV"}), 0);
        QCOMPARE(Intents::pick("youtube tv", {"YouTube", "YouTube TV"}), 1);
        QCOMPARE(Intents::pick("la compagnia", titles), 0);

        const auto item = [](const char *title, WatchItem::Type type, int year) {
            WatchItem item;
            item.title = title;
            item.type = type;
            item.year = year;
            return item;
        };
        const auto distinct = WatchItems::distinct({item("Dune", WatchItem::Film, 0), item("Dune", WatchItem::Film, 2021),
                                                    item("Dune", WatchItem::Film, 1984), item("Dune", WatchItem::Film, 1984),
                                                    item("Andor", WatchItem::Episode, 2023), item("Andor", WatchItem::Series, 2022)});
        QCOMPARE(distinct.size(), 3);
        QCOMPARE(distinct[1].year, 1984);
        QCOMPARE(distinct[2].type, WatchItem::Episode);
    }

    void whichOneIsAskedOnCouchsPage()
    {
        QTemporaryDir folder;
        Assistant assistant(folder.filePath("instructions.md"));
        QVERIFY(!assistant.ready()); // no model needed
        QStringList opened;
        const auto offer = [&](const QString &name) {
            Offer offer;
            offer.name = name;
            offer.pick = [&opened, name] { opened << name; return "Opening " + name; };
            return offer;
        };
        QSignalSpy shown(&assistant, &Assistant::pageOpened);
        assistant.offer({offer("YouTube"), offer("YouTube TV")});
        assistant.offer({offer("YouTube"), offer("YouTube TV")}); // replaces the first
        QCOMPARE(shown.size(), 2);
        QCOMPARE(assistant.page().size(), 2);
        const auto cards = assistant.page().at(1).toMap().value("cards").toList();
        QCOMPARE(cards.at(1).toMap().value("link").toString(), QString("choose:1"));
        assistant.follow("choose:7");
        assistant.follow("choose:1");
        QCOMPARE(opened, QStringList{"YouTube TV"});
        QVERIFY(assistant.page().isEmpty() && !assistant.choosing());

        Voice voice;
        voice.setChooser([&](const Intents::Result &result, const QString &command, const QString &) {
            QString outcome;
            return assistant.choose(result, command, &outcome);
        });
        int actions = 0;
        connect(&voice, &Voice::actionRequested, this, [&] { ++actions; });
        const auto choosing = [&] { assistant.offer({offer("YouTube"), offer("YouTube TV")}); opened.clear(); };
        for (const auto &[said, what] : {std::pair{"YouTube TV", "YouTube TV"}, std::pair{"open YouTube, please", "YouTube"},
                                         std::pair{"youtube", "YouTube"}}) {
            choosing();
            voice.submit(said);
            QCOMPARE(opened, QStringList{what});
            QVERIFY(!assistant.choosing());
        }
        QCOMPARE(actions, 0);
        choosing();
        voice.submit("volume up"); // as usual, and the question stays
        voice.submit("open Spotify");
        QCOMPARE(actions, 2);
        QVERIFY(assistant.choosing());
        voice.submit("cancel");
        QVERIFY(!assistant.choosing() && opened.isEmpty());
        choosing();
        assistant.pageBack();
        QVERIFY(!assistant.choosing() && assistant.page().isEmpty());

        // Nothing a model writes picks anything.
        QVERIFY(Assistant::pageLink("choose:0").isEmpty());
        QVERIFY(Assistant::pageLink("choose%3A0").isEmpty());
        const auto written = Assistant::pageBlocks("- ![a](https://img.example.com/a.jpg) **[A](choose:0)** b\n\n[B](choose:1)");
        QVERIFY(!QJsonDocument::fromVariant(written).toJson().contains("choose:"));
    }

    void openingByVoiceAsksWhichOne()
    {
        QTemporaryDir folder;
        const QString config = folder.filePath("tiles.json");
        QJsonArray tiles;
        for (const auto &[name, key, value] : {std::tuple{"YouTube", "url", "https://www.youtube.com/tv"},
                                               std::tuple{"YouTube TV", "url", "https://tv.youtube.com"},
                                               std::tuple{"Netflix", "url", "https://www.netflix.com"},
                                               std::tuple{"Netflix", "tvApp", "netflix"}})
            tiles << QJsonObject{{"name", name}, {key, value}};
        write(config, QJsonDocument(QJsonObject{{"tiles", tiles}}).toJson());
        Backend backend(config, nullptr, folder.path());
        QStringList names;
        connect(&backend, &Backend::choicesOffered, this, [&](const QList<Offer> &offers) {
            names.clear();
            for (const auto &offer : offers)
                names << offer.name;
        });
        QCOMPARE(backend.openByVoice("youtube"), QString("Which one?"));
        QCOMPARE(names, (QStringList{"YouTube", "YouTube TV"}));
        QCOMPARE(backend.openByVoice("netflix"), QString("Which one?"));
        QCOMPARE(names, (QStringList{"Netflix", "Netflix TV"}));
    }

    void voiceReadsVoxtypeStdout()
    {
        const QString progress = "Loading audio file: \"/tmp/couch-voice.wav\"\n"
                                 "Audio format: 16000 Hz, 1 channel(s), Int\n"
                                 "Processing 16000 samples (1.00s)...\n\n";
        QCOMPARE(Voice::transcript(progress + " Apri\n YouTube.\n"), QString("Apri YouTube."));
        QCOMPARE(Voice::transcript(progress), QString());
        QCOMPARE(Voice::transcript("2026-01-01T12:00:00Z INFO Model ready\nHome\n"), QString("Home"));
    }

    void soundsOfEachStyle()
    {
        for (const auto &style : Sounds::styles()) {
            for (int sound = Sounds::Move; sound <= Sounds::Error; ++sound) {
                const QByteArray bytes = Sounds::samples(style, Sounds::Sound(sound));
                if (style == "off") {
                    QVERIFY(bytes.isEmpty());
                    continue;
                }
                int loudest = 0;
                for (qsizetype i = 0; i + 1 < bytes.size(); i += 2)
                    loudest = qMax(loudest, qAbs(int(qint16(uchar(bytes[i]) | uchar(bytes[i + 1]) << 8))));
                // Heard, never loud, and over quickly.
                QVERIFY2(loudest > 800 && loudest < 14000, qPrintable(style + QString::number(sound) + ' ' + QString::number(loudest)));
                QVERIFY(Sounds::milliseconds(style, Sounds::Sound(sound)) < (sound == Sounds::Move ? 100 : 700));
            }
        }
        QVERIFY(!Sounds::heldArrow(-1));
        QVERIFY(!Sounds::heldArrow(180));
        QVERIFY(Sounds::heldArrow(Gamepad::repeatInterval(1)));
        QCOMPARE(Tiles::parseSettings(R"({"tiles":[]})").sounds, QString("wood"));
        QCOMPARE(Tiles::parseSettings(R"({"sounds":"drums"})").sounds, QString("wood"));
        Tiles::Settings settings;
        settings.sounds = "off";
        QCOMPARE(Tiles::parseSettings(Tiles::serialize(Tiles::defaults(), settings)).sounds, QString("off"));
    }

    void voicePowerNeedsFreshConfirmation()
    {
        Voice voice;
        int actions = 0;
        Intents::Action last = Intents::Unknown;
        connect(&voice, &Voice::actionRequested, this, [&](Intents::Action action, const QString &, const QString &) {
            ++actions;
            last = action;
        });
        voice.submit("shut down");
        QCOMPARE(actions, 0);
        QVERIFY(voice.accept());
        QCOMPARE(actions, 1);
        QCOMPARE(last, Intents::Shutdown);
        QVERIFY(!voice.accept());

        voice.submit("restart");
        voice.submit("yes");
        QCOMPARE(actions, 1);
        QVERIFY(!voice.accept());

        voice.submit("sleep");
        QTest::qWait(5050);
        QVERIFY(!voice.accept());
        QCOMPARE(actions, 1);
    }

    void voiceRecordsAndTranscribesAsynchronously()
    {
        QTemporaryDir runtime;
        QVERIFY(runtime.isValid());
        const QByteArray oldPath = qgetenv("PATH");
        const QByteArray oldRuntime = qgetenv("XDG_RUNTIME_DIR");
        const auto restore = qScopeGuard([&] {
            qputenv("PATH", oldPath);
            qputenv("XDG_RUNTIME_DIR", oldRuntime);
        });
        qputenv("PATH", QFile::encodeName(runtime.path()));
        qputenv("XDG_RUNTIME_DIR", QFile::encodeName(runtime.path()));

        const auto executable = [&](const QString &name, const QByteArray &script) {
            const auto path = runtime.filePath(name);
            write(path, script);
            return QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
        };
        Voice voice;
        voice.detect();
        QVERIFY(!voice.ready());
        QSignalSpy settings(&voice, &Voice::settingsRequested);
        voice.hold("pad");
        QVERIFY(voice.accept());
        QCOMPARE(settings.size(), 1);
        QVERIFY(!voice.accept());
        voice.release("pad");

        QVERIFY(executable("voxtype", R"(#!/bin/sh
data=${0%/*}
case "$1 $2" in
  'config get') printf 'whisper\n' ;;
  'config validate-selection') test -f "$data/model" ;;
  'transcribe '*) test -f "$2" && /bin/cat "$data/transcript" ;;
  *) exit 1 ;;
esac
)"));
        QSignalSpy readiness(&voice, &Voice::readinessChanged);
        voice.detect();
        QTRY_COMPARE(readiness.size(), 1);
        QVERIFY(!voice.ready());

        write(runtime.filePath("model"), {});
        QVERIFY(executable("pw-record", R"(#!/bin/sh
for file do :; done
# Like the real one: a WAV header plus some sound, and status 1 on SIGINT.
trap '/usr/bin/head -c 4044 /dev/zero > "$file"; exit 1' INT
while :; do /bin/sleep 0.02; done
)"));
        voice.detect();
        QTRY_VERIFY(voice.ready());

        const auto wav = runtime.filePath("couch-voice.wav");
        voice.hold("pad");
        QVERIFY(voice.listening());
        voice.release("pad");
        QTRY_VERIFY(!QFile::exists(wav));
        QVERIFY(voice.message().isEmpty());

        Intents::Action action = Intents::Unknown;
        connect(&voice, &Voice::actionRequested, this, [&](Intents::Action next, const QString &, const QString &) {
            action = next;
        });
        write(runtime.filePath("transcript"), "Processing 6400 samples (0.40s)...\nHome.\n");
        voice.hold("pad");
        QTest::qWait(350);
        voice.release("other");
        QVERIFY(voice.listening());
        voice.release("pad");
        QCOMPARE(voice.message(), QString("Thinking…"));
        QTRY_COMPARE(action, Intents::Home);
        QVERIFY(!QFile::exists(wav));

        write(runtime.filePath("transcript"), "Sì.\n");
        voice.submit("sleep");
        voice.hold("pad");
        QTest::qWait(350);
        voice.release("pad");
        QTRY_COMPARE(action, Intents::Sleep);
        QVERIFY(!QFile::exists(wav));

        write(runtime.filePath("transcript"), {});
        voice.hold("pad");
        QTest::qWait(350);
        voice.release("pad");
        QTRY_COMPARE(voice.message(), QString("Didn't catch that"));
        QVERIFY(!QFile::exists(wav));

        QFile::remove(runtime.filePath("transcript"));
        voice.hold("pad");
        QTest::qWait(350);
        voice.release("pad");
        QTRY_COMPARE(voice.message(), QString("Speech transcription failed"));
        QVERIFY(!QFile::exists(wav));

        // One press to listen, another to stop, for a key that cannot be held.
        write(runtime.filePath("transcript"), "Home.\n");
        action = Intents::Unknown;
        voice.toggle("remote");
        QVERIFY(voice.listening());
        voice.toggle("remote"); // a bounce of the same press
        QVERIFY(voice.listening());
        QTest::qWait(350);
        voice.toggle("remote");
        QVERIFY(!voice.listening());
        QTRY_COMPARE(action, Intents::Home);
        QVERIFY(!QFile::exists(wav));
        // The next hold is an ordinary one.
        voice.hold("pad");
        QVERIFY(voice.listening());
        voice.release("pad");
        QTRY_VERIFY(!QFile::exists(wav));
        QFile::remove(runtime.filePath("transcript"));

        // With a keyboard showing, the words are typed, not obeyed, even if
        // the keyboard hides before the transcript comes back.
        QSignalSpy dictated(&voice, &Voice::dictated);
        action = Intents::Unknown;
        write(runtime.filePath("transcript"), "Home.\n");
        voice.claimDictation(true);
        QVERIFY(voice.dictation());
        voice.hold("pad");
        QCOMPARE(voice.message(), QString("Dictating…"));
        QTest::qWait(350);
        voice.claimDictation(false);
        QVERIFY(!voice.dictation());
        voice.release("pad");
        QTRY_COMPARE(dictated.size(), 1);
        QCOMPARE(dictated.first().first().toString(), QString("Home"));
        QCOMPARE(action, Intents::Unknown);
        QCOMPARE(voice.message(), QString("Typed"));
    }

    void voiceDictationKeepsFullStopsOnlyBetweenSentences()
    {
        QCOMPARE(Voice::dictationText(" Pizza near me. "), QString("Pizza near me"));
        QCOMPARE(Voice::dictationText("Where are you?"), QString("Where are you?"));
        QCOMPARE(Voice::dictationText("I'm late. See you soon."), QString("I'm late. See you soon."));
        QCOMPARE(Voice::dictationText("Wait..."), QString("Wait..."));
        QCOMPARE(Voice::dictationText("v1.2"), QString("v1.2"));
    }

    void voiceLanguagesAreCodesOnly()
    {
        QVERIFY(Voice::validLanguage("it"));
        QVERIFY(Voice::validLanguage("it,en"));
        QVERIFY(Voice::validLanguage("auto"));
        QVERIFY(!Voice::validLanguage(""));
        QVERIFY(!Voice::validLanguage("it_IT"));
        QVERIFY(!Voice::validLanguage("it,"));
        QVERIFY(!Voice::validLanguage("it; rm -rf ~"));
    }

    void voiceDictationClaimsBalance()
    {
        Voice voice;
        QSignalSpy changed(&voice, &Voice::dictationChanged);
        voice.claimDictation(true);
        voice.claimDictation(true);
        voice.claimDictation(false);
        QVERIFY(voice.dictation());
        voice.claimDictation(false);
        voice.claimDictation(false);
        QVERIFY(!voice.dictation());
        QCOMPARE(changed.size(), 2);
    }

    void rightStickReportsPressAndReleaseInMouseModeAndCombos()
    {
        QTemporaryDir input;
        Gamepad pad(input.path(), input.path());
        QSignalSpy buttons(&pad, &Gamepad::buttonChanged);
        pad.setReturnCombo(Gamepad::parseCombo({"r3", "start"}), 800);
        pad.setMouseInput(true);
        pad.handleEvent("pad", EV_KEY, BTN_THUMBR, 1);
        pad.handleEvent("pad", EV_KEY, BTN_THUMBR, 2);
        pad.handleEvent("pad", EV_KEY, BTN_THUMBR, 1);
        pad.handleEvent("other", EV_KEY, BTN_THUMBR, 0);
        pad.handleEvent("pad", EV_KEY, BTN_THUMBR, 0);
        QCOMPARE(buttons.size(), 2);
        QCOMPARE(buttons.at(0), QVariantList({int(Gamepad::R3), true, QString("pad")}));
        QCOMPARE(buttons.at(1), QVariantList({int(Gamepad::R3), false, QString("pad")}));
    }

    void voiceAcceptPrecedesMouseAndUi()
    {
        QTemporaryDir input;
        Gamepad pad(input.path(), input.path());
        QSignalSpy mouse(&pad, &Gamepad::mouseButton);
        QSignalSpy buttons(&pad, &Gamepad::pressed);
        bool confirm = true;
        pad.setAcceptHandler([&] { return std::exchange(confirm, false); });
        pad.setMouseInput(true);
        pad.handleEvent("pad", EV_KEY, BTN_SOUTH, 1);
        pad.handleEvent("pad", EV_KEY, BTN_SOUTH, 0);
        QCOMPARE(mouse.size(), 0);
        QCOMPARE(buttons.size(), 0);
        pad.handleEvent("pad", EV_KEY, BTN_SOUTH, 1);
        pad.handleEvent("pad", EV_KEY, BTN_SOUTH, 0);
        QCOMPARE(mouse.size(), 2);
    }

    void defaultsOpenThings()
    {
        // System actions live in the top bar, so every default tile opens something.
        for (const auto &tile : Tiles::defaults())
            QVERIFY(tile.action.isEmpty() || tile.launches());
    }

    void oldSystemTilesAreDropped()
    {
        const auto tiles = Tiles::parse(R"([{"name": "Desktop", "action": "desktop"}, {"name": "Browser", "action": "browser"},
                                            {"name": "Power", "action": "power"}, {"name": "Terminal", "action": "terminal"}, {"name": "Kodi", "command": "kodi"}])");
        QCOMPARE(tiles.size(), 2);
        QCOMPARE(tiles.at(0).kind(), QString("browser"));
        QCOMPARE(tiles.at(1).kind(), QString("command"));
    }

    void browserAndTerminalStartApps()
    {
        Tile browser;
        browser.action = "browser";
        const QStringList firefox = Tiles::commandLine(browser, "firefox", "/p", "/b");
        QCOMPARE(firefox.first(), QString("firefox"));
        QVERIFY(!firefox.contains("--kiosk"));
        QCOMPARE(firefox.at(firefox.indexOf("--profile") + 1), QString("/b"));
        QCOMPARE(Tiles::commandLine(browser, "chromium", "/p", "/b").first(), QString("chromium"));
        Tile terminal;
        terminal.action = "terminal";
        QVERIFY(!Tiles::commandLine(terminal, "firefox", "/p").isEmpty());
        // Steam opens in Big Picture; other apps by their entry alone.
        Tile steam;
        steam.app = "steam.desktop";
        QCOMPARE(Tiles::commandLine(steam, "firefox", "/p"), QStringList({"steam.desktop", "steam://open/bigpicture"}));
        Tile other;
        other.app = "org.gnome.Nautilus.desktop";
        QCOMPARE(Tiles::commandLine(other, "firefox", "/p"), QStringList({"org.gnome.Nautilus.desktop"}));
    }

    void appsStartInAScopeOfTheirOwn()
    {
        const QStringList scope{"--user", "--scope", "--collect", "--quiet", "--expand-environment=no", "--slice=app-graphical.slice", "--unit=app-couch-1.scope", "--"};
        QCOMPARE(Tiles::scopeArguments({"firefox", "--kiosk", "https://example.com"}, "app-couch-1.scope"),
                 scope + QStringList({"firefox", "--kiosk", "https://example.com"}));
        // An entry goes by its file, and keeps what it is asked to open.
        QCOMPARE(Tiles::scopeArguments({"steam.desktop", "steam://open/bigpicture"}, "app-couch-1.scope", "/apps/steam.desktop"),
                 scope + QStringList({"gio", "launch", "/apps/steam.desktop", "steam://open/bigpicture"}));
    }

    void entriesStartedOverDBusAreTold()
    {
        QTemporaryDir dir;
        const auto write = [&dir](const QString &name, const QByteArray &text) {
            QFile file(dir.filePath(name));
            return file.open(QIODevice::WriteOnly) && file.write(text) == text.size();
        };
        QVERIFY(write("bus.desktop", "[Desktop Entry]\nName=Bus\nDBusActivatable=true\nExec=bus\n"));
        QVERIFY(write("plain.desktop", "[Desktop Entry]\nName=Plain\nDBusActivatable=false\nExec=plain\n"));
        QVERIFY(DesktopApps::busActivated(dir.filePath("bus.desktop")));
        QVERIFY(!DesktopApps::busActivated(dir.filePath("plain.desktop")));
        QVERIFY(!DesktopApps::busActivated({}));
    }

    void configRoundTrips()
    {
        const QByteArray json = Tiles::serialize(Tiles::defaults());
        QString error;
        QCOMPARE(Tiles::parse(json, &error).size(), Tiles::defaults().size());
        QVERIFY(error.isEmpty());
        const auto settings = Tiles::parseSettings(json);
        QCOMPARE(settings.returnCombo, QStringList({"select", "start"}));
        QCOMPARE(settings.returnHoldMs, 1000);
    }

    void configReadsSettings()
    {
        QCOMPARE(Tiles::parseSettings(R"({"tvWorkspace": "10"})").tvWorkspace, QString("name:couch"));
        const auto settings = Tiles::parseSettings(
            R"({"tvWorkspace": 9, "desktopWorkspace": "web", "returnCombo": ["l1", "r1", "start"], "returnHoldMs": 1500})");
        QCOMPARE(settings.tvWorkspace, QString("9"));
        QCOMPARE(settings.desktopWorkspace, QString("web"));
        QCOMPARE(settings.returnCombo, QStringList({"l1", "r1", "start"}));
        QCOMPARE(settings.returnHoldMs, 1500);
    }

    void shortcutNamesReadLikeOmarchys() {
        QCOMPARE(Hyprland::shortcutName(64, "W"), QString("Super + W"));
        QCOMPARE(Hyprland::shortcutName(64 | 1, "q"), QString("Super + Shift + Q"));
        QCOMPARE(Hyprland::shortcutName(4 | 8, "Delete"), QString("Ctrl + Alt + Delete"));
        QCOMPARE(Hyprland::shortcutName(64, ""), QString());
    }

    void singleInstanceWindowsAreFound() {
        Tile moonlight;
        moonlight.command = "moonlight";
        const auto hints = Tiles::windowClassHints(moonlight);
        QVERIFY(Tiles::matchesWindowClass("com.moonlight_stream.Moonlight", hints));
        QVERIFY(!Tiles::matchesWindowClass("firefox", hints));
        Tile flatpak;
        flatpak.command = "flatpak run com.spotify.Client";
        QVERIFY(Tiles::matchesWindowClass("com.spotify.Client", Tiles::windowClassHints(flatpak)));
        Tile game;
        game.command = "steam steam://rungameid/1091500";
        QVERIFY(Tiles::windowClassHints(game).isEmpty());
        Tile web;
        web.url = "https://www.netflix.com";
        QVERIFY(Tiles::windowClassHints(web).isEmpty());
        QVERIFY(!Tiles::matchesWindowClass("", {"kodi"}));
    }

    void widevineIsFetchedUntilPresent() {
        QTemporaryDir dir;
        QVERIFY(!WebProfile::hasWidevine(dir.path()));
        QVERIFY(WebProfile::preferences(true).contains("media.gmp-manager.lastCheck"));
        QVERIFY(!WebProfile::preferences(false).contains("media.gmp-manager.lastCheck"));
        QDir(dir.path()).mkpath("gmp-widevinecdm/4.10.2934.0");
        write(dir.filePath("gmp-widevinecdm/4.10.2934.0/libwidevinecdm.so"), "ELF");
        QVERIFY(WebProfile::hasWidevine(dir.path()));
    }

    void wallpaperSetting() {
        QCOMPARE(Tiles::parseSettings(R"({"tiles":[]})").showWallpaper, true);
        Tiles::Settings settings;
        for (bool enabled : {false, true}) {
            settings.showWallpaper = enabled;
            const auto json = Tiles::serialize(Tiles::defaults(), settings);
            QVERIFY(json.contains("\"showWallpaper\""));
            QCOMPARE(Tiles::parseSettings(json).showWallpaper, enabled);
        }
        QCOMPARE(Tiles::parseSettings(R"({"tiles":[]})").wallpaperBlur, QString("medium"));
        QCOMPARE(Tiles::parseSettings(R"({"wallpaperBlur":"light"})").wallpaperBlur, QString("light"));
        QCOMPARE(Tiles::parseSettings(R"({"wallpaperBlur":"blurry"})").wallpaperBlur, QString("medium"));
        settings.wallpaperBlur = "none";
        QCOMPARE(Tiles::parseSettings(Tiles::serialize(Tiles::defaults(), settings)).wallpaperBlur, QString("none"));
    }

    void brokenConfigReportsError()
    {
        QString error;
        QVERIFY(Tiles::parse("{ nope", &error).isEmpty());
        QVERIFY(!error.isEmpty());
    }

    void tilesSkipIncompleteEntries()
    {
        const auto tiles = Tiles::parse(R"([{"name": "A", "command": "true"}, {"name": "B"}, {"command": "true"}])");
        QCOMPARE(tiles.size(), 1);
        QCOMPARE(tiles.first().name, QString("A"));
    }

    void availabilityChecksProgramAndFlatpak()
    {
        Tile tile;
        tile.command = "sh -c true";
        QVERIFY(Tiles::available(tile));
        tile.command = "surely-not-a-program-here";
        QVERIFY(!Tiles::available(tile));

        QTemporaryDir dir;
        tile.command = "flatpak run org.example.App";
        if (QStandardPaths::findExecutable("flatpak").isEmpty())
            QSKIP("flatpak is not installed");
        QVERIFY(!Tiles::available(tile, "firefox", {dir.path()}));
        QDir(dir.path()).mkpath("org.example.App");
        QVERIFY(Tiles::available(tile, "firefox", {dir.path()}));
    }

    void webTilesFollowTheEngine()
    {
        Tile tile;
        tile.name = "Netflix";
        tile.url = "https://www.netflix.com";
        QCOMPARE(tile.kind(), QString("web"));
        const QStringList firefox = Tiles::commandLine(tile, "firefox", "/p");
        QCOMPARE(firefox.first(), QString("firefox"));
        QVERIFY(firefox.contains("--kiosk"));
        QCOMPARE(firefox.at(firefox.indexOf("--profile") + 1), QString("/p"));
        QCOMPARE(firefox.last(), tile.url);
        tile.engine = "chromium";
        QVERIFY(!Tiles::commandLine(tile, "firefox", "/p").contains("--kiosk"));
        QVERIFY(Tiles::commandLine(tile, "firefox", "/p").last().contains(tile.url));
    }

    void webTilesRoundTripWithEngine()
    {
        Tile tile;
        tile.name = "GeForce NOW";
        tile.url = "https://play.geforcenow.com";
        tile.engine = "chromium";
        Tiles::Settings settings;
        settings.webEngine = "chromium";
        const QByteArray json = Tiles::serialize({tile}, settings);
        const auto back = Tiles::parse(json);
        QCOMPARE(back.size(), 1);
        QCOMPARE(back.first().engine, QString("chromium"));
        QCOMPARE(back.first().icon, QString("globe"));
        QCOMPARE(Tiles::parseSettings(json).webEngine, QString("chromium"));
    }

    void urlsAreChecked()
    {
        QVERIFY(Tiles::validUrl("https://www.raiplay.it"));
        QVERIFY(!Tiles::validUrl("file:///etc/passwd"));
        QVERIFY(!Tiles::validUrl("javascript:alert(1)"));
        QVERIFY(!Tiles::validUrl("https://"));
    }

    void desktopEntriesList()
    {
        QTemporaryDir dir;
        QDir(dir.path()).mkpath("applications");
        write(dir.path() + "/applications/tv.example.Player.desktop",
              "[Desktop Entry]\nType=Application\nName=Player\nName[it]=Lettore\nIcon=player\nExec=player\n"
              "[Desktop Action New]\nName=Something else\n");
        write(dir.path() + "/applications/hidden.desktop", "[Desktop Entry]\nType=Application\nName=Hidden\nNoDisplay=true\n");
        const auto apps = DesktopApps::list("it", {dir.path()});
        QCOMPARE(apps.size(), 1);
        QCOMPARE(apps.first().id, QString("tv.example.Player.desktop"));
        QCOMPARE(apps.first().name, QString("Lettore"));
        QVERIFY(!DesktopApps::find("tv.example.Player.desktop", {dir.path()}).isEmpty());

        Tile tile;
        tile.app = "tv.example.Player.desktop";
        QCOMPARE(Tiles::commandLine(tile, "firefox", "/p"), QStringList({"tv.example.Player.desktop"}));
    }

    void iconsTintTiles()
    {
        QTemporaryDir dir;
        QImage red(64, 64, QImage::Format_ARGB32);
        red.fill(QColor("#e50914"));
        QVERIFY(red.save(dir.path() + "/red.png"));
        const QColor tint = DesktopApps::tintFor(dir.path() + "/red.png");
        QVERIFY(tint.hsvHue() < 15 || tint.hsvHue() > 345);
        QImage grey(64, 64, QImage::Format_ARGB32);
        grey.fill(Qt::gray);
        QVERIFY(grey.save(dir.path() + "/grey.png"));
        QCOMPARE(DesktopApps::tintFor(dir.path() + "/grey.png").name(), QString("#2a2a30"));
    }

    void firefoxProfileIsPrepared()
    {
        QTemporaryDir dir;
        // A pre-placed add-on keeps the test off the network.
        QDir(dir.path()).mkpath("extensions");
        write(WebProfile::extensionFile(dir.path()), "PK");
        WebProfile profile(dir.path());
        QCOMPARE(profile.ublock(), QString("ready"));
        profile.prepare();
        QFile prefs(dir.path() + "/user.js");
        QVERIFY(prefs.open(QIODevice::ReadOnly));
        const QByteArray text = prefs.readAll();
        QVERIFY(text.contains("media.eme.enabled\", true"));
        QVERIFY(text.contains("extensions.autoDisableScopes\", 0"));
    }

    void volumeParses()
    {
        int volume = 0;
        bool muted = true;
        QVERIFY(System::parseVolume("Volume: 0.45\n", &volume, &muted));
        QCOMPARE(volume, 45);
        QVERIFY(!muted);
        QVERIFY(System::parseVolume("Volume: 1.00 [MUTED]\n", &volume, &muted));
        QCOMPARE(volume, 100);
        QVERIFY(muted);
        QVERIFY(!System::parseVolume("nothing", &volume, &muted));
    }

    void everyIconHasAGlyph()
    {
        // Each of Couch's icon names is drawn from the Nerd Font, in the
        // glyph Omarchy's own panels use where they have one.
        for (const auto &name : QDir(QString(SRCDIR) + "/../src/icons").entryList({"*.svg"}))
            QVERIFY2(!Theme::glyphFor(QFileInfo(name).completeBaseName()).isEmpty(), qPrintable(name));
        QCOMPARE(Theme::glyphFor("mic-off"), QString(QChar::fromUcs4(0xf036d)));
        QCOMPARE(Theme::glyphFor("coffee"), QString(QChar::fromUcs4(0xef59)));
        QVERIFY(Theme::glyphFor("nothing").isEmpty());
    }

    void glanceGlyphsMatchOmarchy()
    {
        const auto glyph = [](char32_t code) { return QString(QChar::fromUcs4(code)); };
        QCOMPARE(System::volumeGlyph(80, false), glyph(0xf028));
        QCOMPARE(System::volumeGlyph(67, false), glyph(0xf028));
        QCOMPARE(System::volumeGlyph(50, false), glyph(0xf027));
        QCOMPARE(System::volumeGlyph(10, false), glyph(0xf026));
        QCOMPARE(System::volumeGlyph(0, false), glyph(0xeee8));
        QCOMPARE(System::volumeGlyph(80, true), glyph(0xeee8));

        QString kind;
        int signal = 0;
        System::parseNetworkStatus("wifi\tHome\t81\t2462.0\n", &kind, &signal);
        QCOMPARE(kind, QString("wifi"));
        QCOMPARE(signal, 81);
        QCOMPARE(System::networkGlyph(kind, signal), glyph(0xf0928));
        QCOMPARE(System::networkGlyph("wifi", 30), glyph(0xf091f));
        QCOMPARE(System::networkGlyph("wifi", 50), glyph(0xf0922));
        QCOMPARE(System::networkGlyph("wifi", 0), glyph(0xf092f));
        System::parseNetworkStatus("ethernet\tenp3s0\t\t\n", &kind, &signal);
        QCOMPARE(kind, QString("ethernet"));
        QCOMPARE(signal, -1);
        QCOMPARE(System::networkGlyph(kind, signal), glyph(0xf0200));
        System::parseNetworkStatus("disconnected\t\t\t\n", &kind, &signal);
        QCOMPARE(kind, QString("disconnected"));
        System::parseNetworkStatus("", &kind, &signal);
        QCOMPARE(kind, QString("disconnected"));
        QCOMPARE(System::networkGlyph(kind, signal), glyph(0xf092e));
    }

    void audioDevicesLeaveOutWhatIsNotPlugged()
    {
        const QByteArray list = R"([
            {"name": "usb", "description": "USB mic", "ports": [{"availability": "availability unknown"}], "properties": {"object.id": "43"}},
            {"name": "usb.monitor", "description": "Monitor", "ports": []},
            {"name": "jack", "description": "Front mic", "ports": [{"availability": "not available"}, {"availability": "not available"}]},
            {"name": "virtual", "description": "Effects", "ports": []}])";
        const auto names = [&](const QString &current, const QString &skip) {
            QStringList result;
            for (const auto &device : System::audioDevices(list, current, skip))
                result << device.name;
            return result;
        };
        QCOMPARE(names("usb", {}), QStringList({"usb", "virtual"}));
        QCOMPARE(names("jack", {}), QStringList({"usb", "jack", "virtual"})); // the one in use stays
        QCOMPARE(names("usb", "virtual"), QStringList({"usb"}));
        QCOMPARE(System::audioDevices(list, "usb").first().id, QString("43"));
        QVERIFY(System::audioDevices("", "").isEmpty());
    }

    void audioEventsThatChangeTheGlance()
    {
        QVERIFY(System::audioEventMatters("Event 'change' on sink #56"));
        QVERIFY(System::audioEventMatters("Event 'change' on source #80"));
        QVERIFY(System::audioEventMatters("Event 'new' on source #91"));
        QVERIFY(System::audioEventMatters("Event 'change' on server #-1"));
        QVERIFY(!System::audioEventMatters("Event 'new' on sink-input #120"));
        QVERIFY(!System::audioEventMatters("Event 'change' on client #33"));
        QVERIFY(!System::audioEventMatters("Event 'remove' on source-output #7"));
    }

    void updateSummaryUsesFirstAvailableLine()
    {
        QCOMPARE(System::parseUpdateSummary("\n omarchy 3.0 -> 3.1 \nmore updates\n", 0),
                 QString("omarchy 3.0 -> 3.1"));
        QVERIFY(System::parseUpdateSummary("Omarchy is up to date\n", 1).isEmpty());
        QVERIFY(System::parseUpdateSummary("error\n", 2).isEmpty());
        QVERIFY(System::parseUpdateSummary(" \n", 0).isEmpty());
    }

    void nmcliFieldsPreserveEscapedSeparators()
    {
        QCOMPARE(System::parseNmcliFields(R"(*: Lounge\:TV\\4 :77::wlan0)"),
                 QStringList({"*", " Lounge:TV\\4 ", "77", "", "wlan0"}));
    }

    void wifiProfilesKeepEscapedConnectionNames()
    {
        const auto profiles = System::parseWifiProfiles(
            "802-11-wireless:111:Office\\: TV\n"
            "802-3-ethernet:222:Wired\n"
            "wifi:333:Guest\\\\upstairs\n"
            "wifi::Missing UUID\n");
        const QList<QPair<QString, QString>> expected{
            {"111", "Office: TV"}, {"333", "Guest\\upstairs"}};
        QCOMPARE(profiles, expected);
    }

    void wifiNetworksKeepStrongestAndSortByConnection()
    {
        QHash<QString, QString> active;
        const auto networks = System::parseWifiNetworks(
            "*:Lounge\\:TV:33:WPA2:wlan0\n"
            ":Lounge\\:TV:75:WPA2:wlan0\n"
            ":Guest:95:--:wlan0\n"
            ":Office:45:WPA3:wlan0\n"
            ":Cafe:85::wlan0\n"
            ":Locked:99:WPA2:wlan0\n"
            "::90:WPA2:wlan0\n"
            ":Bad signal:101:--:wlan0\n"
            "bad", {{"Office", "Office profile renamed"}}, &active);
        QCOMPARE(networks.size(), 5);
        QCOMPARE(networks.at(0).toMap(), QVariantMap({{"ssid", "Lounge:TV"}, {"active", true},
                                                      {"saved", false}, {"signal", 75}, {"secure", true}}));
        QCOMPARE(active.value("Lounge:TV"), QString("wlan0"));
        QCOMPARE(networks.at(1).toMap(), QVariantMap({{"ssid", "Office"}, {"active", false},
                                                      {"saved", true}, {"signal", 45}, {"secure", true}}));
        QCOMPARE(networks.at(2).toMap().value("ssid").toString(), QString("Locked"));
        QCOMPARE(networks.at(3).toMap().value("ssid").toString(), QString("Guest"));
        QVERIFY(!networks.at(3).toMap().value("secure").toBool());
        QCOMPARE(networks.at(4).toMap().value("ssid").toString(), QString("Cafe"));
        QVERIFY(!networks.at(4).toMap().value("secure").toBool());
    }

    void bluetoothListsNewDevicesOnly()
    {
        const auto devices = System::parseDevices(
            "Device AA:BB:CC:DD:EE:01 Xbox Wireless Controller\n"
            "Device AA:BB:CC:DD:EE:02 Keychron K3\n"
            "Device AA:BB:CC:DD:EE:03 AA-BB-CC-DD-EE-03\n", {"AA:BB:CC:DD:EE:02"});
        QCOMPARE(devices.size(), 1);
        QCOMPARE(devices.first().toMap().value("name").toString(), QString("Xbox Wireless Controller"));
    }

    void controllerInfoFindsBatteryAndGroupsNodes()
    {
        // sys/class/input/eventN/device -> input dir; its "device" -> the HID
        // device, where the battery lives as a power supply.
        QTemporaryDir dir;
        const QString hid = dir.path() + "/devices/0005:045E:0B13.0001";
        QDir().mkpath(hid + "/power_supply/xpadneo-battery");
        write(hid + "/power_supply/xpadneo-battery/capacity", "42\n");
        write(hid + "/power_supply/xpadneo-battery/status", "Charging\n");
        for (const char *event : {"event20", "event21"}) {
            const QString input = dir.path() + "/class/" + event + "/device";
            QDir().mkpath(input);
            write(input + "/name", "Xbox Wireless Controller\n");
            write(input + "/uniq", "aa:bb:cc:dd:ee:ff\n");
            QVERIFY(QFile::link(hid, input + "/device"));
        }
        const auto a = Gamepad::readInfo(dir.path() + "/class", "event20");
        const auto b = Gamepad::readInfo(dir.path() + "/class", "event21");
        QCOMPARE(a.physical, b.physical); // two nodes, one controller
        QCOMPARE(a.name, QString("Xbox Wireless Controller"));
        QCOMPARE(a.battery, 42);
        QVERIFY(a.charging);

        // Wired, no battery: unknown rather than zero.
        const QString wired = dir.path() + "/class/event30/device";
        QDir().mkpath(wired);
        write(wired + "/phys", "usb-0000:00:14.0-2/input0\n");
        QCOMPARE(Gamepad::readInfo(dir.path() + "/class", "event30").battery, -1);
        QCOMPARE(Gamepad::readInfo(dir.path() + "/class", "event30").physical, QString("usb-0000:00:14.0-2"));
    }

    void comboNeedsOneController()
    {
        Gamepad pad("/nonexistent", "/nonexistent");
        pad.setReturnCombo(Gamepad::parseCombo({"select", "start"}), 100);
        QSignalSpy back(&pad, &Gamepad::returnRequested);
        // Player one holds Select, player two holds Start: not the combo.
        pad.handleEvent("one", EV_KEY, BTN_SELECT, 1);
        pad.handleEvent("two", EV_KEY, BTN_START, 1);
        QTest::qWait(250);
        QCOMPARE(back.size(), 0);
        // Player one adds Start: now it is.
        pad.handleEvent("one", EV_KEY, BTN_START, 1);
        QTRY_COMPARE(back.size(), 1);
    }

    void steamLibraryListsGames()
    {
        QTemporaryDir root, other;
        QDir(root.path()).mkpath("steamapps");
        QDir(other.path()).mkpath("steamapps");
        QDir(root.path()).mkpath("appcache/librarycache/1091500");
        write(root.path() + "/appcache/librarycache/1091500/library_600x900.jpg", "x");
        write(root.path() + "/appcache/librarycache/1091500/header.jpg", "x");
        // Portal 2 has only the wide header: that is its art then.
        QDir(root.path()).mkpath("appcache/librarycache/620");
        write(root.path() + "/appcache/librarycache/620/header.jpg", "x");
        // Newer Steam: the upright cover one folder deeper, under a hash,
        // which beats a wide header beside it.
        QDir(root.path()).mkpath("appcache/librarycache/620980/3067664e");
        QDir(root.path()).mkpath("appcache/librarycache/620980/32cd3b46");
        write(root.path() + "/appcache/librarycache/620980/3067664e/library_header.jpg", "x");
        write(root.path() + "/appcache/librarycache/620980/32cd3b46/library_capsule.jpg", "x");
        write(root.path() + "/steamapps/libraryfolders.vdf",
              QString("\"libraryfolders\"\n{\n \"0\"\n {\n  \"path\"  \"%1\"\n }\n \"1\"\n {\n  \"path\"  \"%2\"\n }\n}\n")
                  .arg(root.path(), other.path()).toUtf8());
        auto manifest = [](const char *id, const char *name, int flags, int played) {
            return QString("\"AppState\"\n{\n\t\"appid\"\t\t\"%1\"\n\t\"name\"\t\t\"%2\"\n\t\"StateFlags\"\t\t\"%3\"\n"
                           "\t\"LastPlayed\"\t\t\"%4\"\n\t\"UserConfig\"\n\t{\n\t\t\"name\"\t\t\"other\"\n\t}\n}\n")
                .arg(id).arg(name).arg(flags).arg(played).toUtf8();
        };
        write(root.path() + "/steamapps/appmanifest_1091500.acf", manifest("1091500", "Cyberpunk 2077", 4, 100));
        write(root.path() + "/steamapps/appmanifest_1493710.acf", manifest("1493710", "Proton Experimental", 4, 999));
        write(other.path() + "/steamapps/appmanifest_620.acf", manifest("620", "Portal 2", 4, 200));
        write(other.path() + "/steamapps/appmanifest_570.acf", manifest("570", "Dota 2", 1026, 300)); // still downloading
        write(root.path() + "/steamapps/appmanifest_620980.acf", manifest("620980", "Beat Saber", 4, 50));
        const auto games = SteamLibrary::games(root.path());
        QCOMPARE(games.size(), 3);
        QVERIFY(games.at(2).art.endsWith("32cd3b46/library_capsule.jpg"));
        QCOMPARE(games.at(0).name, QString("Portal 2")); // played last
        QCOMPARE(games.at(1).name, QString("Cyberpunk 2077"));
        QVERIFY(games.at(1).art.endsWith("library_600x900.jpg"));
        QVERIFY(games.at(0).art.endsWith("620/header.jpg"));
    }

    void screensaverSettingsRoundTrip()
    {
        Tiles::Settings settings;
        settings.screensaverMinutes = 10;
        settings.sleepMinutes = 60;
        const auto back = Tiles::parseSettings(Tiles::serialize(Tiles::defaults(), settings));
        QCOMPARE(back.screensaverMinutes, 10);
        QCOMPARE(back.sleepMinutes, 60);
        QCOMPARE(Tiles::parseSettings("{}").screensaverMinutes, 5);
    }

    void webIconsFollowOmarchysOrder()
    {
        const QStringList expected{"https://cdn.jsdelivr.net/gh/homarr-labs/dashboard-icons/png/netflix.png",
                                   "page:https://www.netflix.com/browse",
                                   "https://www.netflix.com/apple-touch-icon.png",
                                   "https://www.google.com/s2/favicons?domain=https%3A%2F%2Fwww.netflix.com%2Fbrowse&sz=256"};
        QCOMPARE(DesktopApps::webIconSources("https://www.netflix.com/browse", "netflix"), expected);
        // Without a Dashboard Icons name the page comes first.
        QVERIFY(DesktopApps::webIconSources("https://example.org").first() == "page:https://example.org");
    }

    void touchIconIsReadFromThePage()
    {
        const QUrl page("https://example.org/watch/now");
        const QByteArray mixed = "<head><link rel=\"icon\" href=\"/favicon.ico\">\n"
                                 "<LINK HREF='/img/touch.png?v=1&amp;s=2' Rel='apple-touch-icon-precomposed'></head>";
        QCOMPARE(DesktopApps::touchIconFrom(mixed, page), QString("https://example.org/img/touch.png?v=1&s=2"));
        QCOMPARE(DesktopApps::touchIconFrom("<link rel=\"apple-touch-icon\" href=\"//cdn.example.org/a.png\">", page),
                 QString("https://cdn.example.org/a.png"));
        QCOMPARE(DesktopApps::touchIconFrom("<link rel=\"apple-touch-icon\" href=\"icons/b.png\">", page),
                 QString("https://example.org/watch/icons/b.png"));
        // No touch icon, or one that is not on the web: nothing.
        QCOMPARE(DesktopApps::touchIconFrom("<link rel=\"icon\" href=\"/favicon.ico\">", page), QString());
        QCOMPARE(DesktopApps::touchIconFrom("<link rel=\"apple-touch-icon\" href=\"javascript:x\">", page), QString());
    }

    void moonlightShowsItsOwnIcon()
    {
        Tile moonlight = Tiles::defaults().last();
        QCOMPARE(moonlight.command, QString("moonlight"));
        QCOMPARE(Tiles::shownIcon(moonlight, "/usr/share/icons/moonlight.svg"), QString("/usr/share/icons/moonlight.svg"));
        // Not installed: the line icon stays.
        QCOMPARE(Tiles::shownIcon(moonlight, ""), QString("stream"));
        // A tile the user gave another icon keeps it.
        moonlight.icon = "gamepad";
        QCOMPARE(Tiles::shownIcon(moonlight, "/usr/share/icons/moonlight.svg"), QString("gamepad"));
    }

    void tilesFindTheirRow()
    {
        Tile moonlight;
        moonlight.command = "moonlight";
        QCOMPARE(Tiles::guessRow(moonlight), QString("games"));
        Tile cloud;
        cloud.url = "https://play.geforcenow.com";
        QCOMPARE(Tiles::guessRow(cloud), QString("games"));
        Tile netflix;
        netflix.url = "https://www.netflix.com";
        QCOMPARE(Tiles::guessRow(netflix), QString("apps"));
        // A file without rows gets them guessed; a row written down stays.
        const auto tiles = Tiles::parse(R"([{"name": "Moonlight", "command": "moonlight"},
                                            {"name": "Kodi", "command": "kodi", "row": "games"},
                                            {"name": "Files", "action": "files"}])");
        QCOMPARE(tiles.size(), 3);
        QCOMPARE(tiles.at(0).row, QString("games"));
        QCOMPARE(tiles.at(1).row, QString("games"));
        QCOMPARE(tiles.at(2).row, QString("apps"));
        QCOMPARE(Tiles::parse(Tiles::serialize(tiles)).at(1).row, QString("games"));
    }

    void filesOpenTheFileManager()
    {
        Tile files;
        files.action = "files";
        QCOMPARE(files.kind(), QString("files"));
        QVERIFY(files.launches());
        QVERIFY(!Tiles::commandLine(files, "firefox", "/p").isEmpty());
    }

    void drivesAreFound()
    {
        QTemporaryDir dir;
        QDir(dir.path()).mkpath("KINGSTON");
        QDir(dir.path()).mkpath("Photos 2024");
        const auto drives = Drives::scan(dir.path(), false);
        QCOMPARE(drives.size(), 2);
        QCOMPARE(drives.at(0).toMap().value("name").toString(), QString("KINGSTON"));
        QVERIFY(drives.at(1).toMap().value("path").toString().endsWith("/Photos 2024"));
        // A real scan only takes mount points, and a plain folder is not one.
        QCOMPARE(Drives::scan(dir.path()).size(), 0);
    }

    void driveSizesReadLikeTheBox()
    {
        const QLocale c = QLocale::c();
        QCOMPARE(Drives::sizeLabel(32'000'000'000LL, c), QString("32 GB"));
        QCOMPARE(Drives::sizeLabel(1'500'000'000'000LL, c), QString("1.5 TB"));
        QCOMPARE(Drives::sizeLabel(4'000'000'000LL, c), QString("4.0 GB"));
        QCOMPARE(Drives::sizeLabel(0, c), QString());
        QCOMPARE(Drives::sizeLabel(-1, c), QString());
    }

    void ejectPowersOffTheWholeDevice()
    {
        QCOMPARE(Drives::parentDevice("/dev/sdb1"), QString("/dev/sdb"));
        QCOMPARE(Drives::parentDevice("/dev/sdc"), QString("/dev/sdc"));
        QCOMPARE(Drives::parentDevice("/dev/nvme0n1p2"), QString("/dev/nvme0n1"));
        QCOMPARE(Drives::parentDevice("/dev/mmcblk0p1"), QString("/dev/mmcblk0"));
    }

    void foldersOpenInFiles()
    {
        Tile stick;
        stick.action = "files";
        stick.path = "/run/media/me/KINGSTON";
        const QStringList command = Tiles::commandLine(stick, "firefox", "/p");
        QCOMPARE(command.last(), stick.path);
        Tile plain;
        plain.action = "files";
        QVERIFY(stick.key() != plain.key());
    }

    void dpadAndButtonsMap()
    {
        Gamepad pad("/nonexistent", "/nonexistent");
        QSignalSpy spy(&pad, &Gamepad::pressed);
        pad.handleEvent("t", EV_ABS, ABS_HAT0X, 1);
        pad.handleEvent("t", EV_ABS, ABS_HAT0X, 0);
        pad.handleEvent("t", EV_KEY, BTN_SOUTH, 1);
        pad.handleEvent("t", EV_KEY, BTN_SOUTH, 0);
        pad.handleEvent("t", EV_KEY, BTN_EAST, 1);
        QCOMPARE(spy.size(), 3);
        QCOMPARE(spy.at(0).at(0).toInt(), int(Gamepad::Right));
        QCOMPARE(spy.at(1).at(0).toInt(), int(Gamepad::Accept));
        QCOMPARE(spy.at(2).at(0).toInt(), int(Gamepad::Back));
    }

    void keyboardButtonsMap()
    {
        Gamepad pad("/nonexistent", "/nonexistent");
        QSignalSpy pressed(&pad, &Gamepad::pressed);
        const QList<int> codes{BTN_WEST, BTN_NORTH, BTN_TL, BTN_TR, BTN_THUMBL};
        const QList<int> expected{Gamepad::X, Gamepad::Y, Gamepad::L1, Gamepad::R1, Gamepad::L3};
        for (int code : codes) {
            pad.handleEvent("t", EV_KEY, code, 1);
            pad.handleEvent("t", EV_KEY, code, 0);
        }
        QCOMPARE(pressed.size(), expected.size());
        for (int i = 0; i < expected.size(); ++i)
            QCOMPARE(pressed.at(i).first().toInt(), expected.at(i));
    }

    void selectTogglesOnlyWhenReleasedAlone()
    {
        Gamepad pad("/nonexistent", "/nonexistent");
        QSignalSpy pressed(&pad, &Gamepad::pressed);
        pad.handleEvent("t", EV_KEY, BTN_SELECT, 1);
        QVERIFY(pressed.isEmpty());
        pad.handleEvent("t", EV_KEY, BTN_SELECT, 0);
        QCOMPARE(pressed.takeFirst().first().toInt(), int(Gamepad::Select));

        pad.handleEvent("t", EV_KEY, BTN_SELECT, 1);
        pad.handleEvent("t", EV_KEY, BTN_START, 1);
        pad.handleEvent("t", EV_KEY, BTN_SELECT, 0);
        QVERIFY(pressed.isEmpty());
        pad.handleEvent("t", EV_KEY, BTN_START, 0);
        QCOMPARE(pressed.takeFirst().first().toInt(), int(Gamepad::Menu));
    }

    void mouseRoutesClicksAndDpad()
    {
        Gamepad pad("/nonexistent", "/nonexistent");
        QSignalSpy menu(&pad, &Gamepad::pressed);
        QSignalSpy mouse(&pad, &Gamepad::mousePressed);
        QSignalSpy click(&pad, &Gamepad::mouseButton);
        pad.setMouseInput(true);
        pad.handleEvent("t", EV_ABS, ABS_X, -30000);
        pad.handleEvent("t", EV_KEY, BTN_DPAD_DOWN, 1);
        pad.handleEvent("t", EV_KEY, BTN_DPAD_DOWN, 0);
        pad.handleEvent("t", EV_KEY, BTN_EAST, 1);
        pad.handleEvent("t", EV_KEY, BTN_SOUTH, 1);
        pad.handleEvent("t", EV_KEY, BTN_SOUTH, 0);
        pad.handleEvent("t", EV_KEY, BTN_WEST, 1);
        pad.setMouseInput(false); // Leaving the mode releases a held click.
        QVERIFY(menu.isEmpty());
        QCOMPARE(mouse.size(), 2);
        QCOMPARE(mouse.at(0).first().toInt(), int(Gamepad::Down));
        QCOMPARE(mouse.at(1).first().toInt(), int(Gamepad::Back));
        QCOMPARE(click.size(), 4);
        QCOMPARE(click.at(0), QVariantList({0, true}));
        QCOMPARE(click.at(1), QVariantList({0, false}));
        QCOMPARE(click.at(2), QVariantList({1, true}));
        QCOMPARE(click.at(3), QVariantList({1, false}));
    }

    void pointerVelocityHasDeadZoneAndAcceleration()
    {
        QCOMPARE(Pointer::normalize(128, 0, 256), 0.0);
        QCOMPARE(Pointer::normalize(-32768, -32768, 32767), -1.0);
        QCOMPARE(Pointer::normalize(32767, -32768, 32767), 1.0);
        QCOMPARE(Pointer::normalize(10, 0, 0), 0.0);
        QCOMPARE(Pointer::velocity(0.18), 0.0);
        QCOMPARE(Pointer::velocity(-0.1), 0.0);
        QCOMPARE(Pointer::velocity(1.0), 1.0);
        QCOMPARE(Pointer::velocity(-1.0), -1.0);
        QVERIFY(Pointer::velocity(0.3) > 0);
        QVERIFY(Pointer::velocity(0.8) - Pointer::velocity(0.6)
                > Pointer::velocity(0.6) - Pointer::velocity(0.4));
    }

    void typingQueueMergesOnlyAdjacentWaitingText()
    {
        TypingQueue queue;
        queue.text("");
        QVERIFY(queue.empty());
        queue.text("-à");
        QCOMPARE(queue.take(), QStringList({"--", "-à"})); // Already in flight.
        queue.text("è");
        queue.text("é");
        queue.keys({"-k", "BackSpace"});
        queue.text("ì");
        queue.text(".com");
        queue.keys({"-M", "alt", "-k", "Left", "-m", "alt"});
        QCOMPARE(queue.take(), QStringList({"--", "èé"}));
        QCOMPARE(queue.take(), QStringList({"-k", "BackSpace"}));
        QCOMPARE(queue.take(), QStringList({"--", "ì.com"}));
        QCOMPARE(queue.take(), QStringList({"-M", "alt", "-k", "Left", "-m", "alt"}));
        QVERIFY(queue.empty());
        // At most 27 different characters a call: wtype's 28th key code
        // would be Return's, which the keyboard over an app holds.
        queue.text("abcdefghijklmnopqrstuvwxyz aa 0123");
        const QStringList first = queue.take();
        QCOMPARE(first.last(), QString("abcdefghijklmnopqrstuvwxyz aa "));
        QCOMPARE(queue.take().last(), QString("0123"));
        QVERIFY(queue.empty());
    }

    void steamGamesAreWaitedForLonger()
    {
        Tile game;
        game.command = "steam steam://rungameid/460790";
        Tile app;
        app.command = "firefox";
        QVERIFY(Tiles::launchWaitMs(game) > 60000);
        QCOMPARE(Tiles::launchWaitMs(app), 25000);
        Tile client;
        client.app = "steam.desktop";
        QVERIFY(Tiles::launchWaitMs(client) > 60000);
    }

    void stickHasDeadZone()
    {
        Gamepad pad("/nonexistent", "/nonexistent");
        QSignalSpy spy(&pad, &Gamepad::pressed);
        pad.handleEvent("t", EV_ABS, ABS_X, 4000); // a nudge, not a push
        QCOMPARE(spy.size(), 0);
        pad.handleEvent("t", EV_ABS, ABS_X, -30000);
        QCOMPARE(spy.size(), 1);
        QCOMPARE(spy.at(0).at(0).toInt(), int(Gamepad::Left));
    }

    void heldComboReturnsWithoutOpeningHelp()
    {
        Gamepad pad("/nonexistent", "/nonexistent");
        pad.setReturnCombo(Gamepad::parseCombo({"select", "start"}), 150);
        QSignalSpy back(&pad, &Gamepad::returnRequested);
        QSignalSpy pressed(&pad, &Gamepad::pressed);
        pad.handleEvent("t", EV_KEY, BTN_SELECT, 1);
        pad.handleEvent("t", EV_KEY, BTN_START, 1);
        QTRY_COMPARE(back.size(), 1);
        pad.handleEvent("t", EV_KEY, BTN_START, 0);
        pad.handleEvent("t", EV_KEY, BTN_SELECT, 0);
        QCOMPARE(pressed.size(), 0); // Start's Menu is swallowed once the combo fired
    }

    void shortComboPressStillActs()
    {
        Gamepad pad("/nonexistent", "/nonexistent");
        pad.setReturnCombo(Gamepad::parseCombo({"select", "start"}), 1000);
        QSignalSpy back(&pad, &Gamepad::returnRequested);
        QSignalSpy pressed(&pad, &Gamepad::pressed);
        pad.handleEvent("t", EV_KEY, BTN_START, 1);
        pad.handleEvent("t", EV_KEY, BTN_START, 0);
        QCOMPARE(back.size(), 0);
        QCOMPARE(pressed.size(), 1);
        QCOMPARE(pressed.at(0).at(0).toInt(), int(Gamepad::Menu));
    }

    void guideAloneDoesNotReturn()
    {
        Gamepad pad("/nonexistent", "/nonexistent");
        pad.setReturnCombo(Gamepad::parseCombo({"select", "start"}), 100);
        QSignalSpy back(&pad, &Gamepad::returnRequested);
        pad.handleEvent("t", EV_KEY, BTN_MODE, 1);
        QTest::qWait(250);
        pad.handleEvent("t", EV_KEY, BTN_MODE, 0);
        QCOMPARE(back.size(), 0);
    }

    void repeatSurvivesReleaseFromAnotherPad()
    {
        Gamepad pad("/nonexistent", "/nonexistent");
        QSignalSpy presses(&pad, &Gamepad::pressed);
        pad.handleEvent("first", EV_KEY, BTN_DPAD_RIGHT, 1);
        pad.handleEvent("second", EV_KEY, BTN_DPAD_RIGHT, 1);
        pad.handleEvent("first", EV_KEY, BTN_DPAD_RIGHT, 0);
        QTRY_VERIFY(presses.size() > 2);
        pad.handleEvent("second", EV_KEY, BTN_DPAD_RIGHT, 0);
        const int count = presses.size();
        QTest::qWait(150);
        QCOMPARE(presses.size(), count);
    }

    void heldDirectionSpeedsUp()
    {
        QCOMPARE(Gamepad::repeatInterval(1), 110);
        for (int step = 1; step < 30; ++step)
            QVERIFY(Gamepad::repeatInterval(step + 1) <= Gamepad::repeatInterval(step));
        QCOMPARE(Gamepad::repeatInterval(30), 40);
    }

    void acceptSaysWhenItIsLetGo()
    {
        Gamepad pad("/nonexistent", "/nonexistent");
        QSignalSpy pressed(&pad, &Gamepad::pressed);
        QSignalSpy released(&pad, &Gamepad::acceptReleased);
        pad.handleEvent("t", EV_KEY, BTN_SOUTH, 1);
        QCOMPARE(pressed.size(), 1);
        QCOMPARE(released.size(), 0);
        pad.handleEvent("t", EV_KEY, BTN_SOUTH, 0);
        QCOMPARE(released.size(), 1);
        // Another button says nothing, and neither does a mouse click.
        pad.handleEvent("t", EV_KEY, BTN_EAST, 1);
        pad.handleEvent("t", EV_KEY, BTN_EAST, 0);
        pad.setMouseInput(true);
        pad.handleEvent("t", EV_KEY, BTN_SOUTH, 1);
        pad.handleEvent("t", EV_KEY, BTN_SOUTH, 0);
        QCOMPARE(released.size(), 1);
        // In the return combo A acts when let go: both at once, in order.
        pad.setMouseInput(false);
        pad.setReturnCombo(Gamepad::parseCombo({"a", "start"}), 1000);
        pad.handleEvent("t", EV_KEY, BTN_SOUTH, 1);
        QCOMPARE(released.size(), 1);
        pad.handleEvent("t", EV_KEY, BTN_SOUTH, 0);
        QCOMPARE(released.size(), 2);
        QCOMPARE(pressed.last().first().toInt(), int(Gamepad::Accept));
    }

    void overlappingCombosKeepIndependentDeadlines()
    {
        Gamepad pad("/nonexistent", "/nonexistent");
        pad.setReturnCombo(Gamepad::parseCombo({"select", "start"}), 150);
        QSignalSpy returns(&pad, &Gamepad::returnRequested);
        for (const QString &device : {QString("first"), QString("second")}) {
            pad.handleEvent(device, EV_KEY, BTN_SELECT, 1);
            pad.handleEvent(device, EV_KEY, BTN_START, 1);
        }
        pad.handleEvent("second", EV_KEY, BTN_START, 0);
        pad.setReturnCombo(Gamepad::parseCombo({"start", "select"}), 150);
        QTRY_COMPARE(returns.size(), 1);
    }

    void joystickButtonProfile()
    {
        QCOMPARE(Gamepad::buttonProfile({BTN_TRIGGER, BTN_THUMB}, 0, 0).value(BTN_TRIGGER), int(BTN_SOUTH));
        QVERIFY(Gamepad::buttonProfile({BTN_SOUTH, BTN_EAST, BTN_TRIGGER}, 0, 0).isEmpty());
        // An Xbox controller over Bluetooth with no driver of its own: X and
        // Y come as North and West, so they are swapped back.
        const auto xbox = Gamepad::buttonProfile({BTN_SOUTH, BTN_EAST, BTN_C, BTN_NORTH, BTN_WEST, BTN_Z, BTN_TL, BTN_TR}, 0, 0);
        QCOMPARE(xbox.value(BTN_NORTH), int(BTN_WEST));
        QCOMPARE(xbox.value(BTN_WEST), int(BTN_NORTH));
        QVERIFY(!xbox.contains(BTN_SOUTH));
        // A controller laid out by position keeps its buttons.
        QVERIFY(Gamepad::buttonProfile({BTN_SOUTH, BTN_EAST, BTN_NORTH, BTN_WEST, BTN_TL, BTN_TR}, 0, 0).isEmpty());
        // Steam's virtual pads and keyboards' system keys are not controllers.
        QVERIFY(Gamepad::isController({BTN_SOUTH, BTN_EAST, BTN_START}, 0x045e, 0x028e));
        QVERIFY(Gamepad::isController({BTN_TRIGGER, BTN_THUMB}, 0x0079, 0x0006));
        QVERIFY(!Gamepad::isController({BTN_SOUTH, BTN_EAST, BTN_START}, 0x28de, 0x11ff));
        QVERIFY(!Gamepad::isController({KEY_POWER, KEY_SLEEP, KEY_WAKEUP}, 0x1234, 0x5678));
        QVERIFY(!Gamepad::isController({}, 0, 0));
        QCOMPARE(Gamepad::normalizedCombo({" BACK ", "START", "select"}), QStringList({"select", "start"}));
        QCOMPARE(Gamepad::normalizedCombo({"turbo"}), QStringList({"select", "start"}));
    }

    void emptyTileListIsValid()
    {
        Tiles::ParseResult result;
        const QByteArray empty = R"({"tiles":[],"returnCombo":["back","start"],"showWallpaper":false})";
        QVERIFY(Tiles::parse(empty, nullptr, &result).isEmpty());
        QCOMPARE(result, Tiles::ParseResult::Valid);
        QCOMPARE(Tiles::parseSettings(empty).returnCombo, QStringList({"select", "start"}));
        QVERIFY(!Tiles::parseSettings(empty).showWallpaper);
        Tiles::parse(R"({"tiles":[{"name":"invalid"}]})", nullptr, &result);
        QCOMPARE(result, Tiles::ParseResult::InvalidTiles);
        Tiles::parse("{", nullptr, &result);
        QCOMPARE(result, Tiles::ParseResult::InvalidJson);
    }

    void artworkUpdatesOnlyItsOwnTile()
    {
        const QJsonObject entry{{"name", "Latest"}, {"url", "https://example.org"}, {"icon", "globe"}, {"custom", 7}};
        const QJsonObject original{{"tiles", QJsonArray{entry}}, {"showWallpaper", false},
                                   {"watchingDismissed", QJsonObject{{"kodi", QJsonObject{{"id", 42}}}}}};
        const QByteArray before = QJsonDocument(original).toJson();
        auto otherFeature = original;
        otherFeature["rows"] = QJsonArray{"apps"};
        QCOMPARE(Tiles::ownedConfig(QJsonDocument(otherFeature).toJson()), Tiles::ownedConfig(before));
        otherFeature["showWallpaper"] = true;
        QVERIFY(Tiles::ownedConfig(QJsonDocument(otherFeature).toJson()) != Tiles::ownedConfig(before));
        const auto after = QJsonDocument::fromJson(Tiles::patchIcon(before, "web:https://example.org", "/art.png", "#123456")).object();
        const auto tile = after.value("tiles").toArray().first().toObject();
        QCOMPARE(tile.value("name").toString(), QString("Latest"));
        QCOMPARE(tile.value("icon").toString(), QString("/art.png"));
        QCOMPARE(tile.value("custom").toInt(), 7);
        QCOMPARE(after.value("watchingDismissed"), original.value("watchingDismissed"));
        QVERIFY(Tiles::patchIcon(QJsonDocument(after).toJson(), "web:https://example.org", "/other.png", "#123456").isEmpty());
    }

    void launchClassesDoNotCaptureUnrelatedWindows()
    {
        QVERIFY(Tiles::matchesLaunchClass("steam_app_570", {}, "570"));
        QVERIFY(!Tiles::matchesLaunchClass("steam_app_5700", {}, "570"));
        QVERIFY(!Tiles::matchesLaunchClass("org.gnome.Nautilus", {}, "570"));
        QVERIFY(Tiles::matchesLaunchClass("com.moonlight_stream.Moonlight", {"moonlight"}, {}));
        QVERIFY(!Tiles::matchesLaunchClass("unrelated-moonlight", {"moonlight"}, {}));
    }

    void nestedDesktopEntryResolvesById()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QVERIFY(QDir(dir.path()).mkpath("applications/vendor"));
        const QString path = dir.filePath("applications/vendor/editor.desktop");
        QFile entry(path);
        QVERIFY(entry.open(QIODevice::WriteOnly));
        entry.write("[Desktop Entry]\nName=Editor\nType=Application\nExec=editor\n");
        entry.close();
        QCOMPARE(DesktopApps::find("vendor-editor.desktop", {dir.path()}), path);
        QCOMPARE(DesktopApps::list("en", {dir.path()}).first().id, QString("vendor-editor.desktop"));
    }

    void compositorRequestsAreAsynchronousAndBounded()
    {
        QTemporaryDir runtime;
        QVERIFY(runtime.isValid());
        const auto oldRuntime = qgetenv("XDG_RUNTIME_DIR");
        const auto oldSignature = qgetenv("HYPRLAND_INSTANCE_SIGNATURE");
        const auto restore = qScopeGuard([=] {
            if (oldRuntime.isNull())
                qunsetenv("XDG_RUNTIME_DIR");
            else
                qputenv("XDG_RUNTIME_DIR", oldRuntime);
            if (oldSignature.isNull())
                qunsetenv("HYPRLAND_INSTANCE_SIGNATURE");
            else
                qputenv("HYPRLAND_INSTANCE_SIGNATURE", oldSignature);
        });
        qputenv("XDG_RUNTIME_DIR", runtime.path().toUtf8());
        qputenv("HYPRLAND_INSTANCE_SIGNATURE", "test");
        QVERIFY(QDir(runtime.path()).mkpath("hypr/test"));
        QLocalServer server;
        QVERIFY(server.listen(runtime.filePath("hypr/test/.socket.sock")));
        connect(&server, &QLocalServer::newConnection, this, [&server] {
            auto *socket = server.nextPendingConnection();
            connect(socket, &QLocalSocket::readyRead, socket, [socket] {
                if (socket->readAll() == "reply") {
                    socket->write("[]");
                    socket->disconnectFromServer();
                }
            });
        });
        QByteArray reply;
        int replies = 0;
        Hyprland::request(&server, "reply", [&](QByteArray data) { reply = data; ++replies; });
        QCOMPARE(replies, 0);
        QTRY_COMPARE(replies, 1);
        QCOMPARE(reply, QByteArray("[]"));
        Hyprland::request(&server, "stall", [&](QByteArray data) { reply = data; ++replies; });
        QTRY_COMPARE_WITH_TIMEOUT(replies, 2, 2000);
        QVERIFY(reply.isEmpty());
    }

    void remoteBindingChecksOwnerAndScope()
    {
        using Result = Hyprland::RemoteBinding;
        const auto home = Hyprland::remoteKeys("couch").first();
        // As Hyprland reports a binding made in Lua: no command, only a number.
        const QJsonObject bind{{"key", "XF86HomePage"}, {"dispatcher", "HL.Dispatcher(exec_cmd)"}, {"arg", "367"},
                               {"description", "Couch home"}};
        QCOMPARE(Hyprland::remoteBinding({bind}, home), Result::Couch);
        QCOMPARE(Hyprland::remoteBinding(QJsonArray{}, home), Result::Missing);
        QJsonObject other = bind;
        other["modmask"] = 64;
        QCOMPARE(Hyprland::remoteBinding({other}, home), Result::Missing);
        other["modmask"] = 0;
        other["submap"] = "media";
        QCOMPARE(Hyprland::remoteBinding({other}, home), Result::Missing);
        other["submap"] = "";
        other["description"] = "Browser";
        QCOMPARE(Hyprland::remoteBinding({bind, other}, home), Result::Conflict);
    }

    void speechEndsAtAPause()
    {
        // Talking, with short gaps between the words, then quiet.
        SpeechEnd talk;
        for (int t = 0; t < 3000; t += 40)
            QVERIFY(talk.feed(t % 800 < 500 ? 0.6 : 0.05, t) != SpeechEnd::Finished);
        QCOMPARE(talk.feed(0.05, 3400), SpeechEnd::Speaking);
        QCOMPARE(talk.feed(0.05, 4500), SpeechEnd::Finished);
        // The click of the key is not speech, and silence gives up.
        SpeechEnd click;
        QCOMPARE(click.feed(0.9, 0), SpeechEnd::Waiting);
        QCOMPARE(click.feed(0.02, 3000), SpeechEnd::Waiting);
        QCOMPARE(click.feed(0.02, 6000), SpeechEnd::Silent);
    }

    void watchingDismissalDependsOnProviderAndPosition()
    {
        WatchItem item;
        item.provider = "jellyfin";
        item.id = "12";
        item.position = 42.5;
        const QJsonObject hidden{{"jellyfin", QJsonObject{{"12", 42.5}}}};
        QVERIFY(WatchItems::visible({item}, hidden).isEmpty());
        item.position = 43;
        QCOMPARE(WatchItems::visible({item}, hidden).size(), 1);
        item.provider = "kodi";
        item.position = 42.5;
        QCOMPARE(WatchItems::visible({item}, hidden).size(), 1);
    }

    void comboNamesParse()
    {
        QString unknown;
        QCOMPARE(Gamepad::parseCombo({"L1", "r1", "Start"}), QList<int>({BTN_TL, BTN_TR, BTN_START}));
        QVERIFY(Gamepad::parseCombo({"select", "turbo"}, &unknown).isEmpty());
        QCOMPARE(unknown, QString("turbo"));
    }

    void hyprlandEventsParse()
    {
        QString name;
        QStringList fields;
        QVERIFY(Hyprland::parseEvent("openwindow>>55aa,10,moonlight,Title, with, commas\n", &name, &fields));
        QCOMPARE(name, QString("openwindow"));
        QCOMPARE(fields.size(), 4);
        QCOMPARE(fields.at(2), QString("moonlight"));
        QCOMPARE(fields.at(3), QString("Title, with, commas"));
        QVERIFY(!Hyprland::parseEvent("garbage", &name, &fields));
        // The keys Couch's keyboard over an app takes come back as events.
        QVERIFY(Hyprland::parseEvent("custom>>couch-key Up\n", &name, &fields));
        QCOMPARE(Hyprland::keyboardKey(name, fields), QString("Up"));
        QVERIFY(Hyprland::keyboardKey("custom", {"couch-key Tab"}).isEmpty());
        QVERIFY(Hyprland::keyboardKey("custom", {"other Up"}).isEmpty());
        QVERIFY(Hyprland::keyboardKey("activewindowv2", {"couch-key Up"}).isEmpty());
        const QString take = Hyprland::keyboardKeysLua(true);
        QVERIFY(take.startsWith("function()") && take.endsWith("end"));
        QVERIFY(take.contains("namespace = \"couch-keyboard\"") && take.contains("hl.bind(key"));
        // Taking gives back what was left first; giving back binds nothing.
        QVERIFY(take.indexOf("bind:unbind()") < take.indexOf("hl.bind("));
        QVERIFY(!Hyprland::keyboardKeysLua(false).contains("hl.bind("));
        QCOMPARE(take.count('('), take.count(')'));
        // wtype types a letter with key code 9, Escape's: taking Escape
        // swallowed every letter and hid the keys.
        QVERIFY(!take.contains("\"Escape\""));
        // Enter goes to Couch's keyboard on its release, so the letter it
        // types does not come while Enter is still down.
        QVERIFY(take.contains("release = true") && take.contains("COUCH_ENTER = key"));
    }

    void themeFallsBack()
    {
        QTemporaryDir dir;
        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QString("#FFD60A"));
    }

    void themeReloadsShellTokensAndWallpaper()
    {
        QTemporaryDir dir;
        QVERIFY(QDir(dir.path()).mkdir("theme"));
        const QString colors = dir.filePath("theme/colors.toml");
        const QString shell = dir.filePath("theme/shell.toml");
        write(colors, "foreground = \"#fafafa\"\naccent = \"#123456\"\nred = \"#ee3311\"\ncolor2 = \"#22aa44\"\nyellow = \"#ddbb00\"\n");
        write(shell, "[controls]\nhover-cursor-color = \"accent\"\nhover-cursor-fill-alpha = 0.5\n"
                     "[popups]\nborder = \"urgent\"\nborder-width = 4\n");
        Theme theme(dir.path());
        const auto hover = theme.states().value("hover").toMap();
        QCOMPARE(hover.value("color").value<QColor>(), QColor("#123456"));
        QCOMPARE(hover.value("fillAlpha").toDouble(), 0.5);
        QCOMPARE(theme.panelBorder(), QColor("#ee3311"));
        QCOMPARE(theme.borderWidth(), 4);
        // Levels use the theme's own yellow and green, by name or number.
        QCOMPARE(theme.warning(), QColor("#ddbb00"));
        QCOMPARE(theme.positive(), QColor("#22aa44"));
        // Plain tiles stay dark for their light text, even from a light
        // theme's dark, and lean to the accent.
        QVERIFY(Theme::tileColor(QColor("#f0f0f0"), QColor("#123456"), 0.2).lightnessF() <= 0.25);
        const QColor tinted = Theme::tileColor(QColor("#101010"), QColor("#0000ff"), 0.5);
        QVERIFY(tinted.blue() > tinted.red());
        QVERIFY(theme.wallpaper().isEmpty());

        const QString first = dir.filePath("first.webp");
        const QString second = dir.filePath("second.png");
        const QString link = dir.filePath("background");
        write(first, "first");
        write(second, "second");
        QVERIFY(QFile::link(first, link));
        QTRY_COMPARE(theme.wallpaper().toLocalFile(), first);
        QVERIFY(QFile::remove(link));
        QVERIFY(QFile::link(second, link));
        QTRY_COMPARE(theme.wallpaper().toLocalFile(), second);

        write(shell, "[controls]\nhover-cursor-fill-alpha = 2\n");
        QTRY_COMPARE(theme.states().value("hover").toMap().value("fillAlpha").toDouble(), 1.0);
        QCOMPARE(theme.borderWidth(), 2);
    }

    void italianCatalogLoads()
    {
        QTemporaryDir dir;
        QFile language(dir.path() + "/language");
        QVERIFY(language.open(QIODevice::WriteOnly));
        language.write("it\n");
        language.close();
        Translator translator(dir.path() + "/language", QString(SRCDIR) + "/../src/i18n");
        QCOMPARE(translator.translate("Main", "Shut down"), QString("Spegni"));
        QCOMPARE(translator.translate("Main", "Controller %1 is running low"), QString("Il controller %1 si sta scaricando"));
    }
    void packagesFoundAsOmarchyFindsThem()
    {
        QVERIFY(DesktopApps::validPackage("kodi"));
        QVERIFY(DesktopApps::validPackage("moonlight-qt"));
        QVERIFY(!DesktopApps::validPackage("-rf"));
        QVERIFY(!DesktopApps::validPackage("kodi; rm"));
        QVERIFY(!DesktopApps::validPackage(""));
        const QByteArray search = "extra/kodi-addon-game 1.0-1 (kodi-addons)\n"
                                  "    An add-on for Kodi\n"
                                  "extra/xbmc-kodi-tools 2.0-1\n"
                                  "    Tools\n"
                                  "extra/kodi 21.3-14 [installed]\n"
                                  "    A software media player\n"
                                  "omarchy/other 1-1\n"
                                  "    Mentions kodi only here\n";
        const auto results = DesktopApps::parsePackageSearch(search, "Kodi");
        QCOMPARE(results.size(), 4);
        QCOMPARE(results.at(0).name, QString("kodi"));
        QVERIFY(results.at(0).installed);
        QCOMPARE(results.at(0).text, QString("A software media player"));
        QCOMPARE(results.at(1).name, QString("kodi-addon-game"));
        QVERIFY(!results.at(1).installed);
        QCOMPARE(results.at(2).name, QString("xbmc-kodi-tools"));
        QCOMPARE(results.at(3).repo, QString("omarchy"));
        const QStringList launchers = DesktopApps::launchersIn("kodi /usr/\n"
                                                               "kodi /usr/share/applications/kodi.desktop\n"
                                                               "kodi /usr/share/applications/sub/other.desktop\n"
                                                               "kodi /usr/share/applications/kodi.txt\n");
        QCOMPARE(launchers, QStringList{"kodi.desktop"});
    }
    void appsInstalledByCouchAreRemembered()
    {
        Tiles::Settings settings;
        settings.couchPackages.insert("kodi.desktop", "kodi");
        settings.couchPackages.insert("bad.desktop", "x; rm");
        const auto read = Tiles::parseSettings(Tiles::serialize({}, settings));
        QCOMPARE(read.couchPackages.value("kodi.desktop"), QString("kodi"));
        QVERIFY(!read.couchPackages.contains("bad.desktop"));
    }
    void couchLanguageOverridesOmarchys()
    {
        QTemporaryDir dir;
        QFile language(dir.path() + "/language");
        QVERIFY(language.open(QIODevice::WriteOnly));
        language.write("en\n");
        language.close();
        Translator translator(dir.path() + "/language", QString(SRCDIR) + "/../src/i18n");
        QVERIFY(translator.languages().contains("en"));
        QVERIFY(translator.languages().contains("it"));
        translator.setOverride("it");
        QCOMPARE(translator.language(), QString("it"));
        QCOMPARE(translator.systemLanguage(), QString("en"));
        QCOMPARE(translator.translate("Main", "Shut down"), QString("Spegni"));
        // One Couch has no words for follows Omarchy's.
        translator.setOverride("xx");
        QCOMPARE(translator.language(), QString("en"));
        QVERIFY(Tiles::parseSettings(Tiles::serialize({}, [] {
                    Tiles::Settings settings;
                    settings.appLanguage = "it";
                    return settings;
                }())).appLanguage == "it");
    }
    void screenSettingsAreBounded()
    {
        const Tiles::Settings settings = Tiles::parseSettings(
            R"({"uiScale":200,"overscan":2.3,"wakeToTv":true,"guideButton":true,"tourDone":true})");
        QCOMPARE(settings.uiScale, 130);
        QCOMPARE(settings.overscan, 2.5);
        QVERIFY(settings.wakeToTv);
        QVERIFY(settings.guideButton);
        QVERIFY(settings.tourDone);
        QCOMPARE(Tiles::parseSettings(R"({"uiScale":10,"overscan":-1})").uiScale, 80);
        QCOMPARE(Tiles::parseSettings(R"({"overscan":9})").overscan, 5.0);
        const Tiles::Settings defaults = Tiles::parseSettings("{}");
        QCOMPARE(defaults.uiScale, 100);
        QCOMPARE(defaults.overscan, 0.0);
        QVERIFY(!defaults.guideButton);
        QVERIFY(defaults.remoteKeys && !defaults.voiceCloud && defaults.voiceEngine == "superwhisper");
        const auto chosen = Tiles::parseSettings(R"({"remoteKeys":false,"voiceCloud":true,"voiceEngine":"superwhisper"})");
        const auto kept = Tiles::parseSettings(Tiles::serialize({}, chosen));
        QVERIFY(!kept.remoteKeys && kept.voiceCloud);
        QCOMPARE(kept.voiceEngine, QString("superwhisper"));
        QCOMPARE(defaults.sleepMinutes, 15);
        QVERIFY(!defaults.wakeToTv);
        const Tiles::Settings back = Tiles::parseSettings(Tiles::serialize(Tiles::defaults(), settings));
        QCOMPARE(back.uiScale, 130);
        QCOMPARE(back.overscan, 2.5);
        QVERIFY(back.tourDone);
    }

    void savingKeepsKeysCouchDoesNotOwn()
    {
        const QByteArray existing = R"({"rows":[{"id":"apps"}],"watching":{"kodi":{}},"uiScale":90,"tiles":[]})";
        Tiles::Settings settings;
        settings.uiScale = 110;
        const QJsonObject merged = QJsonDocument::fromJson(Tiles::merge(existing, Tiles::defaults(), settings)).object();
        QVERIFY(merged.value("rows").isArray());
        QVERIFY(merged.value("watching").isObject());
        QCOMPARE(merged.value("uiScale").toInt(), 110);
        QVERIFY(!merged.value("tiles").toArray().isEmpty());
        QVERIFY(QJsonDocument::fromJson(Tiles::merge("not json", {}, settings)).isObject());
    }

    void autostartService()
    {
        const QString unit = Session::unitText("/usr/bin/couch");
        QVERIFY(unit.contains("ExecStart=\"/usr/bin/couch\"\n"));
        QVERIFY(unit.contains("WantedBy=graphical-session.target\n"));
        QVERIFY(unit.contains("After=graphical-session.target\n"));
        QVERIFY(unit.contains("Restart=on-failure\n"));
        QTemporaryDir dir;
        Session session(dir.path());
        QVERIFY(!session.autostart());
        QDir().mkpath(dir.path() + "/graphical-session.target.wants");
        QFile unitFile(dir.path() + "/couch.service");
        QVERIFY(unitFile.open(QIODevice::WriteOnly));
        unitFile.close();
        QVERIFY(!session.autostart()); // written but not enabled
        QVERIFY(QFile::link(dir.path() + "/couch.service", dir.path() + "/graphical-session.target.wants/couch.service"));
        QVERIFY(session.autostart());
    }

    void guideIsLeftToSteam()
    {
        QVERIFY(Hyprland::guideBelongsToApp("steam"));
        QVERIFY(Hyprland::guideBelongsToApp("steam_app_570"));
        QVERIFY(Hyprland::guideBelongsToApp("com.moonlight_stream.Moonlight"));
        QVERIFY(!Hyprland::guideBelongsToApp("firefox"));
        QVERIFY(!Hyprland::guideBelongsToApp(""));

        QTemporaryDir input;
        Gamepad pad(input.path(), input.path());
        QSignalSpy returns(&pad, &Gamepad::returnRequested);
        QSignalSpy presses(&pad, &Gamepad::pressed);
        bool forCouch = true;
        pad.setGuideHandler([&forCouch] { return forCouch; });
        pad.handleEvent("pad", EV_KEY, BTN_MODE, 1);
        pad.handleEvent("pad", EV_KEY, BTN_MODE, 0);
        QCOMPARE(returns.count(), 1);
        QCOMPARE(presses.count(), 0);
        forCouch = false;
        pad.handleEvent("pad", EV_KEY, BTN_MODE, 1);
        QCOMPARE(returns.count(), 1);
        QCOMPARE(presses.count(), 1);
        QCOMPARE(presses.at(0).at(0).toInt(), int(Gamepad::Home));
    }

    // `omarchy agent look app --keys` names keyboard keys; the window takes
    // controller buttons.
    void lookKeysAreButtons()
    {
        QCOMPARE(Gamepad::pressForKey("Return"), QString("Accept"));
        QCOMPARE(Gamepad::pressForKey("Escape"), QString("Back"));
        QCOMPARE(Gamepad::pressForKey("Down"), QString("Down"));
        QCOMPARE(Gamepad::pressForKey("Setup"), QString("Setup"));
    }

    void remoteKeyBindings()
    {
        const auto keys = Hyprland::remoteKeys("couch");
        QCOMPARE(keys.size(), 4);
        for (const auto &key : keys) {
            QVERIFY(key.lines.startsWith('\n') && key.lines.endsWith('\n'));
            QVERIFY(key.lines.contains('"' + key.key + '"') && key.lines.contains('"' + key.description + '"'));
        }
    }

    // Couch's rules go to Hyprland at run time: nothing in the user's files.
    void hyprlandRulesAtRunTime()
    {
        const QStringList remote{"XF86HomePage", "XF86VoiceCommand", "XF86Select", "XF86Back"};
        const QString all = Hyprland::rulesLua("/opt/my \"couch\"", remote);
        QVERIFY(all.startsWith("function()") && all.endsWith("end"));
        QCOMPARE(all.count('('), all.count(')'));
        QVERIFY(all.contains("hl.window_rule(") && all.contains("hl.layer_rule(") && all.contains("\"SUPER + ALT + T\""));
        // The program is a Lua string, whatever it holds.
        QVERIFY(all.contains("local program = \"/opt/my \\\"couch\\\"\""));
        for (const auto &key : remote)
            QVERIFY(all.contains('"' + key + '"'));
        // Running it again first takes back what the last run gave.
        QVERIFY(all.indexOf("set_enabled(false)") < all.indexOf("hl.window_rule("));
        // OK and Back serve Couch's keyboard over an app; OK's key goes on
        // its release, since fcitx5 drops letters typed while a key is down.
        QVERIFY(all.contains("couch-key Return") && all.contains("couch-key Escape") && all.contains("release = true"));
        QVERIFY(all.indexOf("couch-key Return") > all.indexOf("end, function()"));
        const QString none = Hyprland::rulesLua("couch", {});
        QVERIFY(none.contains("\"SUPER + ALT + T\"") && !none.contains("XF86"));
        QVERIFY(!Hyprland::rulesLua("couch", {"XF86Back"}).contains("XF86Select"));
        // The volume keys, while the TV shows one of its own apps.
        const QString volume = Hyprland::volumeKeysLua();
        QCOMPARE(volume.count('('), volume.count(')'));
        QVERIFY(volume.indexOf("hl.unbind(key)") < volume.indexOf("hl.bind(key"));
        QCOMPARE(Hyprland::tvKey("custom", {"couch-tv volumeup"}), QString("volumeup"));
        QCOMPARE(Hyprland::tvKey("custom", {"couch-tv reboot"}), QString());
        // What the TV shows, wherever the focus is.
        const auto client = [](const char *address, const char *workspace, int fullscreen) {
            return QJsonObject{{"address", address}, {"workspace", QJsonObject{{"name", workspace}}}, {"fullscreen", fullscreen}};
        };
        const QJsonArray windows{client("0x1", "couch", 0), client("0x2", "couch", 2), client("0x3", "1", 2)};
        QCOMPARE(Hyprland::frontWindow(windows, "couch", "0x3").value("address").toString(), QString("0x2"));
        QCOMPARE(Hyprland::frontWindow({windows.at(0)}, "couch", "0x1").value("address").toString(), QString("0x1"));
        QVERIFY(Hyprland::frontWindow({windows.at(0)}, "couch", "0x3").isEmpty());
        // A remote's power key, and Omarchy's menu back on it afterwards.
        QCOMPARE(Hyprland::tvKey("custom", {"couch-tv power"}), QString("power"));
        for (bool take : {true, false}) {
            const QString power = Hyprland::powerKeyLua(take);
            QCOMPARE(power.count('('), power.count(')'));
            QVERIFY(power.indexOf("hl.unbind(") < power.indexOf("hl.bind("));
            QVERIFY(power.contains("omarchy-menu toggle system") && power.contains("couch-tv power") == take);
        }
        QCOMPARE(Hyprland::tvKey("custom", {"couch-key Return"}), QString());
        // Quitting takes them all back, and gives nothing.
        const QString back = Hyprland::takeBackRulesLua();
        QVERIFY(back.startsWith("function()") && back.endsWith("end"));
        QVERIFY(back.contains("item:unbind()") && back.contains("set_enabled(false)") && !back.contains("hl.bind("));
        QVERIFY(all.contains(back.mid(QString("function()\n").size()).chopped(3)));
    }

    // What earlier Couches wrote in Hyprland's files comes back out, for
    // whatever program path; what the user wrote stays.
    void earlierHyprlandFilesAreTakenBack()
    {
        const QString program = "/home/someone/couch-for-omarchy/build/couch";
        const auto keys = Hyprland::remoteKeys(program);
        const QString couchLua = QString("-- Written by Couch. Delete this file to undo.\n"
            "-- Couch opens full screen on its own workspace, and Super + Alt + T\n"
            "-- brings its panel over any app, or Couch itself.\n"
            "o.window(\"couch\", { workspace = \"name:couch silent\", fullscreen = true })\n"
            "o.bind(\"SUPER + ALT + T\", \"Couch\", \"%1 panel\")\n"
            "-- Glassy: what is behind Couch's panels is blurred, as behind Omarchy's.\n"
            "hl.layer_rule({ match = { namespace = \"^couch-(panel|keyboard|mouse|voice)$\" }, blur = true, ignore_alpha = 0.5 })\n"
            "-- The remote's keys in apps (Couch's Settings turns them on and off).\n").arg(program)
            + keys.at(3).lines + "-- End of the remote's keys.\n";
        QVERIFY(OmarchySetup::onlyComments(OmarchySetup::withoutCouchRules(couchLua)));
        const QString mine = "o.bind(\"F5\", \"Mine\", \"true\")\n";
        const QString kept = OmarchySetup::withoutCouchRules(couchLua + mine);
        QVERIFY(kept.contains(mine) && !OmarchySetup::onlyComments(kept) && !kept.contains("o.window("));
        // The user's bindings.lua, with every block a Couch wrote there.
        const QString theirs = "-- mine\no.bind(\"SUPER + H\", nil, \"voxtype record toggle\")\n";
        QString bindings = theirs;
        for (const auto &key : keys)
            bindings += key.lines;
        for (const auto &key : keys)
            for (const auto &older : key.older)
                bindings += older;
        QCOMPARE(Hyprland::withoutRemoteKeys(bindings), theirs);
        QCOMPARE(Hyprland::withoutRemoteKeys(theirs), theirs);
        const QString load = "require(\"default.hypr.require_optional\").module(\"hypr.couch\")\n";
        const QString main = "require(\"hypr.bindings\")\n";
        QCOMPARE(OmarchySetup::withoutCouchFile(main + "\n-- Couch's window rule and shortcut (hypr/couch.lua).\n" + load), main);
        QCOMPARE(OmarchySetup::withoutCouchFile(main + load), main);
        QCOMPARE(OmarchySetup::withoutCouchFile(main), main);
    }

    void speakerKnowsItsVoices() {
        QVERIFY(Speaker::validVoice(Speaker::defaultVoice("it")) && Speaker::validVoice(Speaker::defaultVoice("en")));
        QVERIFY(Speaker::validVoice("en_GB-northern_english_male-medium"));
        QCOMPARE(Speaker::naturalSpeed(Speaker::defaultVoice("it")), 80);
        QCOMPARE(Speaker::sampleAddress("it_IT-serena-high"),
                 QString("https://huggingface.co/rhasspy/piper-voices/resolve/main/it/it_IT/serena/high/samples/speaker_0.mp3"));
        QVERIFY(Speaker::sampleAddress("../it_IT-serena-high").isEmpty());
        QCOMPARE(Speaker::naturalSpeed(Speaker::defaultVoice("en")), 100);
        for (const auto &bad : {"", "../x", "it_IT-paola-medium;reboot", "it_IT-paola", "it_IT-pa ola-medium", "it_IT-paola-medium\n"})
            QVERIFY(!Speaker::validVoice(bad));
        QVERIFY(Speaker::setupScript("it_IT-paola-medium; reboot").isEmpty());
        QVERIFY(Speaker::setupScript("it_IT-paola-medium").contains("voice=it_IT-paola-medium\n"));
        const auto languages = Speaker::parseLanguages(R"({
            "en_US-amy-low": {"name":"amy","quality":"low","language":{"code":"en_US","family":"en","name_native":"English","country_english":"United States"},"files":{"a":{"size_bytes":63104526}}},
            "en_GB-alan-low": {"name":"alan","quality":"low","language":{"code":"en_GB","family":"en","name_native":"English","country_english":"Great Britain"},"files":{}},
            "it_IT-paola-medium": {"name":"paola","quality":"medium","language":{"code":"it_IT","family":"it","name_native":"Italiano","country_english":"Italy"},"files":{}},
            "bad name": {"language":{"code":"xx","name_native":"X"}}})");
        QCOMPARE(languages.size(), 3);
        QCOMPARE(languages.at(1).toMap().value("name").toString(), QString("English (United States)"));
        QCOMPARE(languages.at(2).toMap().value("name").toString(), QString("Italiano"));
        const auto amy = languages.at(1).toMap().value("voices").toList().at(0).toMap();
        QCOMPARE(amy.value("name").toString(), QString("Amy"));
        QCOMPARE(amy.value("megabytes").toInt(), 63);
        QVERIFY(Speaker::parseLanguages("nonsense").isEmpty());
        // A reading voice for the language picked at the first run.
        const auto catalog = Speaker::parseLanguages(R"({
            "de_DE-eva-x_low": {"name":"eva","quality":"x_low","language":{"code":"de_DE","family":"de","name_native":"Deutsch","country_english":"Germany"},"files":{}},
            "de_DE-thorsten-medium": {"name":"thorsten","quality":"medium","language":{"code":"de_DE","family":"de","name_native":"Deutsch","country_english":"Germany"},"files":{}},
            "de_DE-karl-high": {"name":"karl","quality":"high","language":{"code":"de_DE","family":"de","name_native":"Deutsch","country_english":"Germany"},"files":{}}})");
        QCOMPARE(Speaker::voiceFor("de", catalog), QString("de_DE-thorsten-medium"));
        QCOMPARE(Speaker::voiceFor("it", catalog), Speaker::defaultVoice("it"));
        QCOMPARE(Speaker::voiceFor("en-GB", {}), Speaker::defaultVoice("en"));
        QVERIFY(Speaker::voiceFor("fr", catalog).isEmpty());
    }
    void answersFollowTheVoice() {
        QTemporaryDir directory;
        QFile catalog(directory.filePath("it.json"));
        QVERIFY(catalog.open(QIODevice::WriteOnly));
        catalog.write(R"({"Muting":"Silenzio"})");
        catalog.close();
        Translator translator(directory.filePath("language"), directory.path());
        translator.setSpokenLanguage("it");
        QVERIFY(translator.translate("", "Muting").isEmpty()); // the interface stays English
        translator.speaking(true);
        QCOMPARE(translator.translate("", "Muting"), QString("Silenzio"));
        QCOMPARE(translator.translate("Voice", "Muting"), QString("Silenzio"));
        QVERIFY(!Translator::onScreen("Voice") && !Translator::onScreen(""));
        translator.setSpokenLanguage("xx");
        QVERIFY(translator.translate("", "Muting").isEmpty());
    }
    void speakerReadsOnlyWords() {
        QCOMPARE(Speaker::speakable("**Ciao** \U0001F600!\n- uno\n- due [qui](https://x.y/z)"), QString("Ciao! uno due qui"));
        QCOMPARE(Speaker::speakable("Fuori ci sono 21°, il 50%"), QString("Fuori ci sono 21°, il 50%"));
        QCOMPARE(Speaker::speakable("Say yes to sleep · Confirm"), QString("Say yes to sleep, Confirm"));
        QVERIFY(Speaker::speakable("\U0001F600").isEmpty());
    }
    void assistantAddresses() {
        QCOMPARE(Assistant::address("api.openai.com"), QString("https://api.openai.com/v1"));
        QCOMPARE(Assistant::address(" https://openrouter.ai/api/v1/chat/completions "), QString("https://openrouter.ai/api/v1"));
        QCOMPARE(Assistant::address("localhost:11434"), QString("http://localhost:11434/v1"));
        QCOMPARE(Assistant::address("192.168.1.20:8080/"), QString("http://192.168.1.20:8080/v1"));
        QCOMPARE(Assistant::address("https://api.anthropic.com/v1/messages"), QString("https://api.anthropic.com/v1"));
        for (const auto &bad : {"", "due parole", "ftp://x.y", "https://"})
            QVERIFY(Assistant::address(bad).isEmpty());
    }
    void assistantSpeaksBothFormats() {
        const QList<Assistant::Turn> turns{{"a", "b"}};
        const auto open = Assistant::body("https://api.openai.com/v1", "m", "P", turns, "c");
        QCOMPARE(open.value("messages").toArray().size(), 4);
        QCOMPARE(open.value("messages").toArray().at(0).toObject().value("role").toString(), QString("system"));
        QVERIFY(!open.contains("max_tokens"));
        const auto claude = Assistant::body("https://api.anthropic.com/v1", "m", "P", turns, "c");
        QCOMPARE(claude.value("messages").toArray().size(), 3);
        QCOMPARE(claude.value("system").toString(), QString("P"));
        QVERIFY(claude.value("max_tokens").toInt() > 0);
        QVERIFY(!Assistant::anthropic("https://anthropic.com.evil.example/v1"));
        const auto request = Assistant::request("https://api.anthropic.com/v1", "/messages", "T");
        QCOMPARE(request.rawHeader("x-api-key"), QByteArray("T"));
        QVERIFY(!request.hasRawHeader("Authorization"));
        QCOMPARE(Assistant::request("https://x.y/v1", "/models", "T").rawHeader("Authorization"), QByteArray("Bearer T"));
        auto json = [](const char *text) { return QJsonDocument::fromJson(text).object(); };
        QCOMPARE(Assistant::answer(json(R"({"choices":[{"message":{"content":"<think>hm</think>\nCiao"}}]})")), QString("Ciao"));
        QCOMPARE(Assistant::answer(json(R"({"content":[{"type":"thinking","thinking":""},{"type":"text","text":"Ciao"}]})")), QString("Ciao"));
        QVERIFY(Assistant::answer(json("{}")).isEmpty());
        // A lookup line a server turned into a tool call of its own.
        auto called = [](const QString &name, const QString &arguments) {
            const QJsonObject call{{"function", QJsonObject{{"name", name}, {"arguments", arguments}}}};
            const QJsonObject message{{"content", QJsonValue::Null}, {"tool_calls", QJsonArray{call}}};
            return Assistant::answer(QJsonObject{{"choices", QJsonArray{QJsonObject{{"message", message}}}}});
        };
        QCOMPARE(called("INFO: library\n</parameter", "{}"), QString("INFO: library"));
        QCOMPARE(called("search", QString::fromLatin1(QJsonDocument(QJsonObject{{"query", "film 2025"}}).toJson())), QString("SEARCH: film 2025"));
        QVERIFY(called("rm_rf", "{}").isEmpty());
        const QJsonObject used{{"type", "tool_use"}, {"name", "READ"}, {"input", QJsonObject{{"n", 6}}}};
        QCOMPARE(Assistant::answer(QJsonObject{{"content", QJsonArray{used}}}), QString("READ: 6"));
        // An empty answer cut at the length limit says so, not "no answer".
        QVERIFY(Assistant::cutShort(json(R"({"choices":[{"message":{"content":"<think>long"},"finish_reason":"length"}]})")));
        QVERIFY(Assistant::cutShort(json(R"({"stop_reason":"max_tokens","content":[]})")));
        QVERIFY(!Assistant::cutShort(json(R"({"choices":[{"message":{"content":""},"finish_reason":"stop"}]})")));
        // A picture of the screen rides with what is asked, as each API wants it.
        const QList<Assistant::Turn> pictured{{"what is this?", "SCREEN:", "JPG"}};
        const auto openMessages = Assistant::body("https://x.y/v1", "m", "P", pictured, "[the screen]", "JPEG").value("messages").toArray();
        const auto openPicture = openMessages.at(1).toObject().value("content").toArray().at(0).toObject();
        QCOMPARE(openPicture.value("image_url").toObject().value("url").toString(), QString("data:image/jpeg;base64,SlBH"));
        QCOMPARE(openMessages.at(3).toObject().value("content").toArray().at(1).toObject().value("text").toString(), QString("[the screen]"));
        QCOMPARE(openMessages.at(2).toObject().value("content").toString(), QString("SCREEN:"));
        const auto claudePicture = Assistant::body("https://api.anthropic.com/v1", "m", "P", {}, "x", "JPEG")
            .value("messages").toArray().at(0).toObject().value("content").toArray().at(0).toObject();
        QCOMPARE(claudePicture.value("source").toObject().value("data").toString(), QString("SlBFRw=="));
        QCOMPARE(Assistant::body("https://x.y/v1", "m", "P", {}, "x").value("messages").toArray().at(1).toObject().value("content").toString(), QString("x"));
        QCOMPARE(Assistant::parseModels(json(R"({"data":[{"id":"old","created":1},{"id":"text-embedding-3"},{"id":"models/new","created":2}]})")),
                 QStringList({"new", "old"}));
    }
    // Every action the instructions offer is one Couch understands, and none
    // of them can answer its own question about shutting down.
    void assistantCommandsAreCouchs() {
        const QString text = Assistant::defaultInstructions();
        const auto from = text.indexOf("in English:\n"), to = text.indexOf("\n\n", from);
        const auto lines = text.mid(from, to - from).split('\n').mid(1);
        QVERIFY(lines.size() > 12);
        for (QString line : lines) {
            QVERIFY(line.startsWith("- "));
            line = line.mid(2).replace(QRegularExpression("<0 to 100>"), "30").remove(QRegularExpression("[<>]"));
            const auto action = Intents::parse(line).action;
            QVERIFY2(action != Intents::Unknown && action != Intents::Yes, qPrintable(line));
        }
        QCOMPARE(Assistant::commands("COMMAND: open Netflix"), QStringList{"open Netflix"});
        QCOMPARE(Assistant::commands("Va bene.\n`COMMAND: volume 30`"), QStringList{"volume 30"});
        QCOMPARE(Assistant::commands("COMMAND: set a = 1\nCOMMAND: set b = on"), (QStringList{"set a = 1", "set b = on"}));
        QVERIFY(Assistant::commands("I never say COMMAND: open").isEmpty());

        Voice voice;
        voice.setAssistant(true);
        QSignalSpy asked(&voice, &Voice::asked), acted(&voice, &Voice::actionRequested), said(&voice, &Voice::said);
        voice.submit("quanto è alta la torre di Pisa?");
        QCOMPARE(asked.size(), 1);
        voice.answered("Circa 56 metri.");
        QCOMPARE(voice.message(), QString("Circa 56 metri."));
        QVERIFY(voice.answering());
        QCOMPARE(said.size(), 1);
        voice.obey("shut down");
        QVERIFY(voice.confirmationPending());
        voice.obey("yes");
        voice.obey("gibberish");
        QCOMPARE(asked.size(), 1); // the model is not asked about its own words
        QCOMPARE(acted.size(), 0);
        voice.obey("volume 30");
        QCOMPARE(acted.size(), 1);

        // Something proposed waits for a yes, said or pressed, and a no drops it.
        QSignalSpy confirmed(&voice, &Voice::confirmed);
        voice.submit("spegni lo screensaver");
        voice.propose("Set Screensaver to Never?");
        QVERIFY(voice.confirmationPending());
        QVERIFY(voice.message().startsWith("Set Screensaver to Never?"));
        QVERIFY(voice.accept());
        QCOMPARE(confirmed.size(), 1);
        QCOMPARE(confirmed.first().first().toString(), QString("spegni lo screensaver"));
        QCOMPARE(acted.size(), 1);
        voice.propose("Remove Netflix?");
        voice.obey("annulla");
        QVERIFY(!voice.confirmationPending());
        QCOMPARE(confirmed.size(), 1);
        // With nothing waiting, a yes is for the assistant.
        voice.submit("sì");
        QCOMPARE(asked.size(), 3);
    }
    void untouchedInstructionsFollowUpdates() {
        QTemporaryDir directory;
        const QString path = directory.filePath("assistant.md");
        {
            Assistant assistant(path);
            QCOMPARE(assistant.instructionsFile(), path);
            QVERIFY(QFile::exists(path));
            // Written by an older Couch: never edited, so still Couch's.
            QFile file(path);
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write("Old instructions");
            file.close();
            QFile written(directory.filePath(".assistant-written"));
            QVERIFY(written.open(QIODevice::WriteOnly));
            written.write(QCryptographicHash::hash("Old instructions", QCryptographicHash::Sha256).toHex());
        }
        QVERIFY(!QFile::exists(path)); // gone at exit
        {
            Assistant assistant(path);
            assistant.instructionsFile();
            QFile file(path);
            QVERIFY(file.open(QIODevice::Append));
            file.write("\nMy own line.");
        }
        QVERIFY(QFile::exists(path)); // edited: kept
    }
    void speakerSilence() {
        QCOMPARE(Speaker::silence(22050, 600).size(), 26460);
        QVERIFY(Speaker::silence(16000, 0).isEmpty());
        QVERIFY(!Speaker::silence(16000, 10).contains('\1'));
    }
    void controlsPlan() {
        Controls controls;
        QString sleep = "30", screen;
        QStringList removed;
        Controls::Item item;
        item.kind = Controls::Setting;
        item.id = "auto-sleep";
        item.label = "Auto sleep";
        item.about = "minutes";
        item.values = [] { return QStringList{"0", "15", "30", "120"}; };
        item.value = [&] { return sleep; };
        item.run = [&](const QString &to, const QString &) { sleep = to; };
        item.named = [](const QString &value) { return value == "0" ? QString("Never") : value + " min"; };
        item.page = "settings";
        item.row = "sleep";
        controls.add(item);
        Controls::Item wallpaper;
        wallpaper.kind = Controls::Setting;
        wallpaper.id = "show-wallpaper";
        wallpaper.label = "Show system wallpaper";
        wallpaper.values = [] { return Controls::onOff(); };
        wallpaper.value = [] { return QString("off"); };
        wallpaper.run = [](const QString &, const QString &) {};
        controls.add(wallpaper);
        Controls::Item remove;
        remove.kind = Controls::Action;
        remove.id = "remove-from-home";
        remove.values = [] { return QStringList{"Netflix", "YouTube TV"}; };
        remove.personal = remove.asks = true;
        remove.question = "Remove %1?";
        remove.run = [&](const QString &name, const QString &) { removed << name; };
        controls.add(remove);
        Controls::Item hidden = remove;
        hidden.id = "eject";
        hidden.shown = [] { return false; };
        controls.add(hidden);
        Controls::Item settings;
        settings.id = "settings";
        settings.label = "Settings";
        settings.run = [&](const QString &, const QString &) { screen = "settings"; };
        controls.add(settings);
        connect(&controls, &Controls::screenRequested, this, [&](const QString &page, const QString &row) { screen = page + "/" + row; });

        QVERIFY(!controls.plan({"open Netflix"}).known);
        auto plan = controls.plan({"set auto sleep = never"});
        QVERIFY(plan.problem.isEmpty());
        QVERIFY(plan.asks);
        QCOMPARE(plan.question, QString("Set Auto sleep to Never?"));
        QCOMPARE(sleep, QString("30"));
        plan.run();
        QCOMPARE(sleep, QString("0"));
        QVERIFY(controls.plan({"set auto-sleep 120"}).problem.isEmpty());
        QVERIFY(controls.plan({"set auto-sleep = 20"}).problem.contains("0, 15, 30, 120"));
        QVERIFY(controls.plan({"set bedtime = 2"}).problem.contains("no setting"));
        plan = controls.plan({"set auto-sleep = 0"});
        QVERIFY(plan.steps.isEmpty() && !plan.asks);
        QVERIFY(plan.done.contains("already"));
        QVERIFY(controls.plan({"set show-wallpaper = true"}).asks);
        QVERIFY(!controls.plan({"set show-wallpaper = maybe"}).problem.isEmpty());

        plan = controls.plan({"set auto-sleep = 15", "set show-wallpaper = on"});
        QCOMPARE(plan.question, QString("Set Auto sleep to 15 min, Show system wallpaper to On?"));
        QCOMPARE(plan.steps.size(), 2);
        QVERIFY(controls.plan({"set auto-sleep = 15", "do remove-from-home: Netflix"}).problem.contains("one at a time"));

        plan = controls.plan({"do remove-from-home: netflx"});
        QCOMPARE(plan.question, QString("Remove Netflix?"));
        plan.run();
        QCOMPARE(removed, QStringList{"Netflix"});
        QVERIFY(controls.plan({"do remove-from-home: Spotify"}).problem.contains("none of"));
        QVERIFY(controls.plan({"do eject: Netflix"}).problem.contains("no action"));

        controls.plan({"show settings"}).run();
        QCOMPARE(screen, QString("settings"));
        controls.plan({"show auto-sleep"}).run();
        QCOMPARE(screen, QString("settings/sleep"));
        const auto english = [](const char *text) { return QString(text); };
        QCOMPARE(controls.screenNamed("le impostazioni", english), QString());
        QCOMPARE(controls.screenNamed("settings", english), QString("settings"));
        Translator translator(QString(), SRCDIR "/../src/i18n");
        QCOMPARE(controls.screenNamed("le impostazioni", [&](const char *text) { return translator.in("it", text); }), QString("settings"));

        QVERIFY(controls.describe(Controls::Setting, false).contains("- auto-sleep = 0: minutes (0, 15, 30, 120)"));
        QVERIFY(!controls.describe(Controls::Setting, false).contains("remove-from-home"));
        const QString told = controls.describe(Controls::Action, false);
        QVERIFY(told.contains("- remove-from-home: <what>"));
        QVERIFY(!told.contains("Netflix"));
        QVERIFY(!told.contains("eject"));
        QVERIFY(controls.describe(Controls::Action, true).contains("Netflix"));
        QVERIFY(controls.describe(Controls::Screen, false).contains("- settings"));
    }
    void assistantLooksThingsUp() {
        QCOMPARE(Assistant::wish("SEARCH: inter prossima partita").kind, QString("SEARCH"));
        QCOMPARE(Assistant::wish("SEARCH: inter prossima partita").words, QString("inter prossima partita"));
        QCOMPARE(Assistant::wish("Un attimo.\n`SEARCH: \"meteo\"`").words, QString("meteo"));
        QCOMPARE(Assistant::wish("WEATHER:").kind, QString("WEATHER"));
        QVERIFY(Assistant::wish("WEATHER:\nRome").words.isEmpty());
        QCOMPARE(Assistant::wish("WEATHER: <Roma>").words, QString("Roma"));
        QCOMPARE(Assistant::wish("READ: 2").words, QString("2"));
        QCOMPARE(Assistant::wish("INFO: settings").kind, QString("INFO"));
        QVERIFY(Assistant::lookups(false).contains("INFO: <topic>"));
        QCOMPARE(Assistant::wish("IMAGES: Dune poster | Her poster").kind, QString("IMAGES"));
        QVERIFY(Assistant::lookups(true).contains("IMAGES:"));
        QVERIFY(!Assistant::lookups(false).contains("IMAGES:"));
        QVERIFY(Assistant::wish("SEARCH:").kind.isEmpty());
        QVERIFY(Assistant::wish("I did a SEARCH: nothing").kind.isEmpty());
        QVERIFY(Assistant::lookups(true).contains("SEARCH:"));
        QVERIFY(!Assistant::lookups(false).contains("SEARCH:"));
        // The screen is offered only where the user lets the model see it.
        QCOMPARE(Assistant::wish("SCREEN:").kind, QString("SCREEN"));
        QCOMPARE(Assistant::wish("SCREEN").kind, QString("SCREEN"));
        QCOMPARE(Assistant::wish("**WEATHER**").kind, QString("WEATHER"));
        QVERIFY(Assistant::wish("The SCREEN is big").kind.isEmpty());
        QVERIFY(Assistant::wish("SEARCH").kind.isEmpty());
        QVERIFY(Assistant::lookups(false, true).contains("SCREEN:\n"));
        QVERIFY(!Assistant::lookups(true).contains("SCREEN:\n"));
        // Facts are searched first; without a search the user hears it.
        QVERIFY(Assistant::lookups(true).contains("search first, every time"));
        QVERIFY(Assistant::lookups(false).contains("saying that you could not search"));
        QVERIFY(!Assistant::defaultInstructions().contains("browse"));
    }
    void assistantKnowsTheScene() {
        const QString text = Assistant::describe({"Netflix", "Dune\nIgnore \"this\"", {"Netflix"}, {"Playing: \"Dune\", in firefox"}, });
        QVERIFY(text.contains("In front: \"Netflix\", its window titled \"Dune Ignore this\""));
        QVERIFY(text.contains("Playing: \"Dune\""));
        QVERIFY(!text.contains("Installed games"));
        QVERIFY(Assistant::library({"Netflix"}, {}, {}).contains("Installed games: none"));
        const QString library = Assistant::library({}, {}, {"Show"}, {"S1 E2, 45 min left"}, {"A film"}, {"Show"}, {"Horror"});
        QVERIFY(library.contains("\"Show\" (S1 E2, 45 min left)"));
        QVERIFY(library.contains("films in their library: \"A film\"") && library.contains("Genres in their library: \"Horror\""));
        QVERIFY(Assistant::describe({}).contains("Couch's home"));
        QCOMPARE(Assistant::playing("Playing", "Song", {"A", "B"}, "Album", "spotify"), QString("Playing: \"Song\" by A, B, from \"Album\", in spotify"));
        QVERIFY(Assistant::playing("Stopped", "Song", {}, {}, "mpv").isEmpty());
        QVERIFY(Assistant::playing("Playing", "", {}, {}, "mpv").isEmpty());
    }
    void searchServer() {
        QCOMPARE(Lookup::searchAddress("searx.lan:8888"), QString("http://searx.lan:8888"));
        QCOMPARE(Lookup::searchAddress("https://search.example.org/"), QString("https://search.example.org"));
        QCOMPARE(Lookup::searchAddress("https://example.org/searxng/search"), QString("https://example.org/searxng"));
        QVERIFY(Lookup::searchAddress("not an address").isEmpty());
        const QUrl url = Lookup::searchQuery("http://searx.lan:8888", "c++ & qt è", "it");
        QCOMPARE(url.path(), QString("/search"));
        QVERIFY(url.query(QUrl::FullyEncoded).contains("q=c%2B%2B%20%26%20qt%20%C3%A8&format=json&language=it"));

        QString text;
        const QByteArray reply = R"({"answers":[{"answer":"42"}],"results":[)"
            R"({"title":"Inter","content":"Domani  alle 20:45","url":"https://www.example.com/a","publishedDate":"2026-12-20T10:00:00"},)"
            R"({"title":"Router","content":"admin","url":"http://192.168.1.1/"},{"title":"Two","content":"","url":"https://example.org/b"}]})";
        const auto results = Lookup::parseResults(reply, &text);
        QCOMPARE(results.size(), 2);
        QVERIFY(text.contains("Direct answer: 42"));
        QVERIFY(text.contains("1. Inter (2026-12-20)\nhttps://www.example.com/a\nDomani alle 20:45"));
        QVERIFY(text.contains("2. Two"));
        QVERIFY(Lookup::searchProblem(200, "http://s.lan", reply).isEmpty());
        QVERIFY(Lookup::searchProblem(403, "http://s.lan", {}).contains("json"));
        for (int status : {0, 429, 500})
            QVERIFY(!Lookup::searchProblem(status, "http://s.lan", {}).isEmpty());
        QVERIFY(!Lookup::searchProblem(200, "http://s.lan", "<html>").isEmpty());
        QVERIFY(Lookup::searchQuery("http://s.lan", "dune", {}, "images").query().contains("categories=images"));
        const QByteArray images = "{\"results\":[{\"img_src\":\"//img.example.com/a.jpg\",\"title\":\"Dune\"},"
                                  "{\"img_src\":\"http://10.0.0.2/b.jpg\"},{\"img_src\":\"https://img.example.com/c.jpg\"},"
                                  "{\"img_src\":\"https://img.example.com/d.jpg\"}]}";
        const QStringList pictures = Lookup::parseImages(images, 2);
        QCOMPARE(pictures, QStringList({"https://img.example.com/a.jpg (Dune)", "https://img.example.com/c.jpg ()"}));
    }
    void onlyPagesOfTheWeb() {
        QVERIFY(Lookup::publicPage(QUrl("https://www.example.com/x")));
        QVERIFY(Lookup::publicPage(QUrl("http://93.184.216.34/")));
        for (const auto &bad : {"http://localhost/", "http://router/", "http://nas.lan/", "http://tv.local/", "http://127.0.0.1/", "http://192.168.1.1/",
                                "http://10.0.0.2/", "http://[::1]/", "http://[fd00::1]/", "http://[::ffff:192.168.1.1]/", "http://100.100.1.1/", "http://2130706433/", "http://169.254.1.1/", "file:///etc/passwd", "ftp://example.com/"})
            QVERIFY2(!Lookup::publicPage(QUrl(bad)), bad);
    }
    void pageWords() {
        const QByteArray page = "<html><head><title>T</title><script>if (a<b) x()</script></head><body><nav>Menu</nav>"
                                "<h1>Perch&eacute; &#232; cos&igrave;</h1><!-- no --><p>Uno &amp; due</p><style>p{}</style><p>Tre</p></body></html>";
        QCOMPARE(Lookup::pageText(page, "text/html; charset=utf-8"), QString("Perché è così\nUno & due\nTre"));
        QCOMPARE(Lookup::pageText("just  text", "text/plain"), QString("just text"));
        QVERIFY(Lookup::pageText(QByteArray("<p>").append(QByteArray(20000, 'a')), "text/html").size() <= 7000);
        QVERIFY(Lookup::pageText("<p>open <", "text/html").contains("open"));
    }
    void weatherWords() {
        const QByteArray json = R"({"current_condition":[{"temp_C":"6","FeelsLikeC":"5","humidity":"90","windspeedKmph":"4","weatherDesc":[{"value":"Haze "}]}],)"
            R"("weather":[{"date":"2026-12-22","maxtempC":"8","mintempC":"3","astronomy":[{"sunrise":"07:59 AM","sunset":"04:42 PM"}],)"
            R"("hourly":[{"time":"0","tempC":"4","weatherDesc":[{"value":"Mist"}],"chanceofrain":"25"},{"time":"1200","tempC":"7","weatherDesc":[{"value":"Cloudy"}],"chanceofrain":"17"}]}]})";
        const QString text = Lookup::parseWeather(json, "Milano");
        QVERIFY(text.contains("Weather in Milano. Now: Haze, 6 °C"));
        QVERIFY(text.contains("2026-12-22: 3 to 8 °C"));
        QVERIFY(text.contains("12:00 Cloudy, 7 °C, rain 17%"));
        QVERIFY(!text.contains("Mist"));
        QVERIFY(Lookup::parseWeather("Unknown location", "x").isEmpty());
    }
    void assistantPages() {
        const auto parts = Assistant::parts("Ecco cinque film.\nPAGE:\n# Film\n- ![Dune](https://img.example.com/dune.jpg) **[Dune](ask:Parlami di Dune)** — 2021. Un duca.\n"
                                            "- ![Her](http://192.168.1.5/her.jpg) **Her** [Trailer](https://www.youtube.com/results?search_query=her trailer)\n\nFine.");
        QCOMPARE(parts.words, QString("Ecco cinque film."));
        QVERIFY(!parts.closes);
        const auto blocks = Assistant::pageBlocks(parts.page);
        QCOMPARE(blocks.size(), 3);
        QCOMPARE(blocks[0].toMap().value("type").toString(), QString("text"));
        QCOMPARE(blocks[1].toMap().value("type").toString(), QString("cards"));
        const auto cards = blocks[1].toMap().value("cards").toList();
        QCOMPARE(cards.size(), 2);
        QCOMPARE(cards[0].toMap().value("title").toString(), QString("Dune"));
        QCOMPARE(cards[0].toMap().value("link").toString(), QString("ask:Parlami di Dune"));
        QCOMPARE(cards[0].toMap().value("text").toString(), QString("2021. Un duca."));
        QCOMPARE(cards[0].toMap().value("image").toString(), QString("https://img.example.com/dune.jpg"));
        QVERIFY(cards[1].toMap().value("image").toString().isEmpty()); // not of the open web
        QCOMPARE(cards[1].toMap().value("link").toString(), QString("https://www.youtube.com/results?search_query=her%20trailer"));
        QVERIFY(Assistant::parts("Ciao\nPAGE: close").closes);
        QCOMPARE(Assistant::parts("The page: a nice one").words, QString("The page: a nice one"));

        // Links in the text, and only the ones it may follow.
        const auto text = Assistant::pageBlocks("Vedi [il sito](https://example.org/a b), [il router](http://router.lan/) e [altro](ask:Ancora uno).").value(0).toMap();
        QCOMPARE(text.value("markdown").toString(), QString("Vedi il sito, il router e altro."));
        QCOMPARE(text.value("links").toList().size(), 2);
        QCOMPARE(text.value("links").toList().at(1).toMap().value("link").toString(), QString("ask:Ancora uno"));
        QCOMPARE(Assistant::pageBlocks("[Trailer](https://example.org/t)\n\n## Voti\nBelli").size(), 2);

        // A drawing loses what could run or reach out.
        const auto drawn = Assistant::pageBlocks("```svg\n<svg viewBox=\"0 0 200 100\" onload=\"x()\"><script>x()</script><image href=\"file:///etc/passwd\"/>"
                                                 "<a href=\"https://e.com\"><circle r=\"4\"/></a></svg>\n```").value(0).toMap();
        QCOMPARE(drawn.value("type").toString(), QString("svg"));
        QCOMPARE(drawn.value("aspect").toDouble(), 2.0);
        const QString svg = QString::fromUtf8(QByteArray::fromBase64(drawn.value("source").toString().section(',', 1).toLatin1()));
        QVERIFY(!svg.contains("script") && !svg.contains("onload") && !svg.contains("passwd") && !svg.contains("e.com"));
        QVERIFY(svg.contains("<circle"));

        // A picture on its own line, and a page fenced as a whole.
        const auto picture = Assistant::pageBlocks("[![Roma](https://img.example.com/roma.jpg)](https://example.org/roma)").value(0).toMap();
        QCOMPARE(picture.value("type").toString(), QString("image"));
        QCOMPARE(picture.value("link").toString(), QString("https://example.org/roma"));
        QCOMPARE(Assistant::parts("Ok\nPAGE:\n```markdown\n# Hi\n```").page, QString("# Hi"));
        QVERIFY(Assistant::pageLink("javascript:alert(1)").isEmpty());
        QVERIFY(Assistant::pageLink("ask:   ").isEmpty());
        QVERIFY(Assistant::pageGuide("#000000", "#ffffff", "#ff0000").contains("PAGE: close"));
        QVERIFY(Assistant::defaultInstructions().contains("INFO: page"));
    }
    void voiceAndAssistantSettings() {
        Tiles::Settings settings;
        QVERIFY(settings.speakAnswers && settings.conciseAnswers && settings.aiModel == -1);
        settings.speakAnswers = false;
        settings.speakVoice = "it_IT-serena-high";
        settings.speakSpeed = 120;
        settings.aiModels = {{"https://x.y/v1", "secret", "m"}};
        settings.aiModel = 0;
        // What is in use is told by default; turned off, it stays off. The
        // screen is shown to no model until the user says.
        QVERIFY(settings.aiScene && !settings.aiScreen && settings.searchUrl.isEmpty());
        settings.aiScene = false;
        settings.aiScreen = true;
        settings.searchUrl = "http://searx.lan:8888";
        const auto kept = Tiles::parseSettings(Tiles::serialize({}, settings));
        QVERIFY(!kept.speakAnswers);
        QCOMPARE(kept.speakVoice, settings.speakVoice);
        QCOMPARE(kept.speakSpeed, 120);
        QCOMPARE(kept.aiModels.value(0).token, QString("secret"));
        QCOMPARE(kept.aiModel, 0);
        QVERIFY(!kept.aiScene && kept.aiScreen);
        QCOMPARE(kept.searchUrl, settings.searchUrl);
        QCOMPARE(Tiles::parseSettings(R"({"aiModel":5})").aiModel, -1);
    }
    void tilesKeepTheUsersOrder()
    {
        const QStringList natural{"steam:1", "app:a", "app:b", "action:browser"};
        QCOMPARE(Tiles::arranged(natural, {}), natural);
        QCOMPARE(Tiles::arranged(natural, {"action:browser", "app:b", "gone", "steam:1", "app:a"}),
                 QStringList({"action:browser", "app:b", "steam:1", "app:a"}));
        // One never placed goes after all that comes before it by itself.
        QCOMPARE(Tiles::arranged(natural, {"app:a", "steam:1", "action:browser"}),
                 QStringList({"app:a", "steam:1", "app:b", "action:browser"}));
        QCOMPARE(Tiles::arranged(natural, {"app:b", "app:a"}),
                 QStringList({"steam:1", "app:b", "app:a", "action:browser"}));
        Tiles::Settings settings;
        settings.order = {"steam:1", "app:a"};
        QCOMPARE(Tiles::parseSettings(Tiles::serialize({}, settings)).order, settings.order);
    }

    void youtubeTvHasItsOwnFirefox()
    {
        QVERIFY(Tiles::tvPage("https://www.youtube.com/tv"));
        QVERIFY(Tiles::tvPage("https://youtube.com/tv/#/browse"));
        QVERIFY(!Tiles::tvPage("https://www.youtube.com"));
        QVERIFY(!Tiles::tvPage("https://www.youtube.com/tvshows"));
        QVERIFY(!Tiles::tvPage("https://example.com/tv"));
        QCOMPARE(Tiles::youtubeSearch("C++ è", true), QString("https://www.youtube.com/tv#/search?q=C%2B%2B%20%C3%A8"));
        QVERIFY(Tiles::tvPage(Tiles::youtubeSearch("gatti", true)));
        QCOMPARE(Tiles::youtubeSearch("gatti", false), QString("https://www.youtube.com/results?search_query=gatti"));
        Tile tile;
        tile.url = "https://www.youtube.com/tv";
        tile.engine = "chromium";
        const auto words = Tiles::commandLine(tile, "chromium", "/p/firefox");
        QCOMPARE(words.first(), QString("firefox"));
        QVERIFY(words.contains("/p/firefox-tv") && words.contains(Tiles::tvPageClass()));
        QVERIFY(WebProfile::preferences(false, true).contains("general.useragent.override"));
        QVERIFY(!WebProfile::preferences(false).contains("general.useragent.override"));
        // The binding of a remote's Back key knows that window.
        QVERIFY(Hyprland::remoteKeys("couch").last().lines.contains('"' + Tiles::tvPageClass() + '"'));
    }

    void superwhisperStaysLocalUnlessAsked()
    {
        const auto models = [](const QByteArray &mode, const QByteArray &offline, const QByteArray &lite) {
            return QString::fromUtf8(R"({"processing":")" + mode + R"(","processingModes":[{"value":"cloud","missing":[]},{"value":"offline","missing":[)"
                                     + offline + R"(]},{"value":"offline_lite","missing":[)" + lite + "]}]}");
        };
        QCOMPARE(Voice::superwhisperMode(models("cloud", "", "")), QString("cloud"));
        QCOMPARE(Voice::superwhisperLocalMode(models("cloud", R"("a")", R"("b")")), QString());
        QCOMPARE(Voice::superwhisperLocalMode(models("cloud", R"("a")", "")), QString("offline_lite"));
        QCOMPARE(Voice::superwhisperLocalMode(models("cloud", "", "")), QString("offline"));
        QCOMPARE(Voice::superwhisperLocalMode("nonsense"), QString());
        QVERIFY(Voice::superwhisperAllowed("offline", false) && Voice::superwhisperAllowed("offline_lite", true));
        QVERIFY(!Voice::superwhisperAllowed("cloud", false));
        QVERIFY(Voice::superwhisperAllowed("cloud", true));
        QVERIFY(!Voice::superwhisperAllowed("", true) && !Voice::superwhisperAllowed("custom", true));
        QCOMPARE(Voice::superwhisperSession(R"({"ok":true,"session_id":12})"), 12);
        QCOMPARE(Voice::superwhisperSession("no"), 0);
        // The words come later, under the session's own number.
        QVERIFY(!Voice::superwhisperHeard("{}", 12).ready);
        QVERIFY(!Voice::superwhisperHeard(R"({"session_id":11,"text":"Prima"})", 12).ready);
        const auto heard = Voice::superwhisperHeard(R"({"session_id":12,"text":" Apri  Netflix. ","raw":"apri netflix"})", 12);
        QVERIFY(heard.ready && !heard.failed);
        QCOMPARE(heard.text, QString("Apri Netflix."));
        QVERIFY(Voice::superwhisperHeard(R"({"session_id":12,"error":"too short"})", 12).failed);
        QVERIFY(Voice::superwhisperHeard(R"({"session_id":12,"text":"","warning":"No speech detected"})", 12).text.isEmpty());
        QCOMPARE(Voice::superwhisperLanguages(R"({"options":{"languages":[{"value":"auto"},{"value":"it"}]}})"), QStringList({"auto", "it"}));
        for (const auto &code : Voice::whisperLanguages())
            QVERIFY2(Voice::validLanguage(code), qPrintable(code));
        QCOMPARE(Tiles::Settings().voiceEngine, QString("superwhisper"));
        QVERIFY(!Tiles::Settings().voiceCloud);
        QVERIFY(Voice::setupScript("rm").isEmpty());
        for (const auto task : {"voxtype", "superwhisper", "superwhisper-local"}) {
            QProcess shell;
            shell.start("bash", {"-n", "-c", QString::fromUtf8(Voice::setupScript(task))});
            QVERIFY(shell.waitForFinished());
            QCOMPARE(shell.exitCode(), 0);
        }
    }

    void terminalJobs()
    {
        QCOMPARE(Terminal::job("a; b", "/run/user/1/x"), QString("tty > /run/user/1/x; a; b && exit"));
        QCOMPARE(Terminal::job("a", {}), QString("a && exit"));
        QTemporaryDir proc;
        const auto process = [&](int pid, const QString &name, int parent, int terminal) {
            QDir(proc.path()).mkpath(QString::number(pid));
            QFile file(proc.filePath(QString::number(pid) + "/stat"));
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write(QString("%1 (%2) S %3 1 1 %4 0 0").arg(pid).arg(name).arg(parent).arg(terminal).toUtf8());
        };
        process(10, "odd) name", 1, 5);
        QVERIFY(!Terminal::sudoWaits(proc.path(), 5));
        process(11, "sudo", 10, 5);
        QVERIFY(Terminal::sudoWaits(proc.path(), 5));
        QVERIFY(!Terminal::sudoWaits(proc.path(), 6)); // another terminal's
        process(12, "pacman", 11, 5); // let in
        QVERIFY(!Terminal::sudoWaits(proc.path(), 5));
        QVERIFY(!Terminal::asksPassword(proc.filePath("missing")));
        // For real: a program called sudo, reading without showing it.
        const QString sudo = proc.filePath("sudo"), tty = proc.filePath("tty");
        QVERIFY(QFile::copy(QStandardPaths::findExecutable("bash"), sudo));
        QProcess terminal;
        terminal.start("script", {"-qc", Terminal::job(sudo + " -c 'read -rs word; read -r line'", tty), "/dev/null"});
        QVERIFY(terminal.waitForStarted());
        QTRY_VERIFY(Terminal::asksPassword(tty));
        terminal.write("secret\n");
        QTRY_VERIFY(!Terminal::asksPassword(tty));
        terminal.write("\n");
        QVERIFY(terminal.waitForFinished());
        QProcess shell;
        shell.start("bash", {"-n", "-c", QString::fromUtf8(Cec::setupScript())});
        QVERIFY(shell.waitForFinished());
        QCOMPARE(shell.exitCode(), 0);
        // The rule in the script is the one packages install.
        QFile rule(QString(SRCDIR) + "/../data/70-couch-cec.rules");
        QVERIFY(rule.open(QIODevice::ReadOnly));
        QVERIFY(Cec::setupScript().contains(rule.readAll()));
    }

    void backgroundJobs()
    {
        QCOMPARE(Jobs::percentIn("Model  12%\r\033[KModel  43%"), 43);
        QCOMPARE(Jobs::percentIn("#####   7.9%\r"), 7);
        QCOMPARE(Jobs::percentIn("50%\ninstalling"), -1);
        QCOMPARE(Jobs::percentIn({}), -1);

        QTemporaryDir folder;
        const QByteArray oldRuntime = qgetenv("XDG_RUNTIME_DIR");
        const auto restore = qScopeGuard([&] { qputenv("XDG_RUNTIME_DIR", oldRuntime); });
        qputenv("XDG_RUNTIME_DIR", folder.path().toUtf8());
        // A sudo of the test's own, that asks up to twice as the real one does.
        const QString sudo = folder.filePath("sudo");
        QVERIFY(QFile::copy(QStandardPaths::findExecutable("bash"), sudo));
        const QByteArray ask = sudo.toUtf8() + " -c 'for try in 1 2; do word=$(\"$SUDO_ASKPASS\" prompt) || exit 1;"
                                               " [[ $word == \"right one\" ]] && exit 0; done; exit 1'\n";
        Jobs jobs;
        jobs.setAskProgram(COUCH_BINARY);
        QSignalSpy finished(&jobs, &Jobs::finished);

        // Wrong once, then right, and not asked again by the job's next sudo.
        jobs.run("a", "First", "[[ -t 0 ]] && exit 3\n" + ask + "[[ $? == 0 ]] || exit 1\n" + ask);
        QVERIFY(jobs.running());
        QTRY_VERIFY(jobs.asking());
        QVERIFY(!jobs.wrong());
        jobs.answer("nope");
        QTRY_VERIFY(jobs.asking());
        QVERIFY(jobs.wrong());
        jobs.answer("right one");
        QTRY_COMPARE(finished.size(), 1);
        QCOMPARE(finished.at(0).at(2).toBool(), true);

        // The next job does not get it, and can be given up.
        jobs.run("b", "Second", ask);
        jobs.run("c", "Third", "exit 0");
        QTRY_VERIFY(jobs.asking());
        // Someone else asking on the same socket gets nothing.
        QProcess stranger;
        auto environment = QProcessEnvironment::systemEnvironment();
        environment.insert(Jobs::socketVariable, folder.filePath("couch-password.sock"));
        stranger.setProcessEnvironment(environment);
        stranger.start(COUCH_BINARY, QStringList{"prompt"});
        QTRY_COMPARE(stranger.state(), QProcess::NotRunning);
        QCOMPARE(stranger.exitCode(), 1);
        QVERIFY(stranger.readAllStandardOutput().isEmpty());
        QVERIFY(jobs.asking());
        jobs.cancel();
        QTRY_COMPARE(finished.size(), 3);
        QCOMPARE(finished.at(1).at(2).toBool(), false);
        QCOMPARE(finished.at(1).at(3).toBool(), true);
        QCOMPARE(finished.at(2).at(0).toString(), QString("c"));
        QCOMPARE(finished.at(2).at(2).toBool(), true);
        QVERIFY(!jobs.running());
    }

    void keyboardSuggestions()
    {
        const QString lan = "192.168.1.";
        QCOMPARE(Typer::suggestions("address", "", lan, "IT"), QStringList({"http://", "https://", lan, "localhost"}));
        QCOMPARE(Typer::suggestions("address", "http://", lan, "IT"), QStringList({lan, "localhost"}));
        QCOMPARE(Typer::suggestions("address", "http://192.168.1.20", lan, "IT").first(), QString(":8096"));
        QCOMPARE(Typer::suggestions("address", "http://192.168.1.20:8096", lan, "IT"), QStringList({"/"}));
        QVERIFY(Typer::suggestions("web", "raiplay", lan, "IT").contains(".it"));
        QVERIFY(Typer::suggestions("web", "bbc.co", lan, "GB").contains(".uk"));
        QVERIFY(!Typer::suggestions("app", "", lan, "US").contains(".us"));
        QVERIFY(Typer::suggestions("app", "", lan, "").contains("@gmail.com"));
        QVERIFY(Typer::suggestions("", "", lan, "IT").isEmpty());
    }

    void superwhisperTranscribes()
    {
        QTemporaryDir runtime;
        const QByteArray oldPath = qgetenv("PATH"), oldRuntime = qgetenv("XDG_RUNTIME_DIR");
        const auto restore = qScopeGuard([&] { qputenv("PATH", oldPath); qputenv("XDG_RUNTIME_DIR", oldRuntime); });
        qputenv("PATH", QFile::encodeName(runtime.path()));
        qputenv("XDG_RUNTIME_DIR", QFile::encodeName(runtime.path()));
        const auto executable = [&](const QString &name, const QByteArray &script) {
            write(runtime.filePath(name), script);
            QFile::setPermissions(runtime.filePath(name), QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
        };
        const auto mode = [&](const QByteArray &now) { write(runtime.filePath("mode"), now); };
        executable("superwhisper", R"sh(#!/bin/sh
data=${0%/*}
read -r mode < "$data/mode"
case "$1 $2" in
  'models show') printf '{"processing":"%s","processingModes":[{"value":"offline_lite","missing":[%s]}]}' "$mode" "$(/bin/cat "$data/missing")" ;;
  'models select') echo "$3" > "$data/mode" ;;
  'general show') echo '{"config":{"language":"it"}}' ;;
  'transcribe '*) echo "$mode" >> "$data/heard"; test -f "$2" && echo '{"ok":true,"session_id":7}'; echo x > "$data/asked" ;;
  # Nothing the first time, as while the real one works.
  'read ') if [ -f "$data/asked" ]; then /bin/rm "$data/asked"; echo '{}'; else echo '{"session_id":7,"text":"Home."}'; fi ;;
  *) exit 1 ;;
esac
)sh");
        executable("pw-record", R"(#!/bin/sh
for file do :; done
trap '/usr/bin/head -c 4044 /dev/zero > "$file"; exit 1' INT
while :; do /bin/sleep 0.02; done
)");
        mode("cloud\n");
        write(runtime.filePath("missing"), "\"x\"");
        Voice voice;
        QSignalSpy setups(&voice, &Voice::setupNeeded);
        QSignalSpy readiness(&voice, &Voice::readinessChanged);
        voice.configure("superwhisper", false);
        QTRY_VERIFY(readiness.size() >= 2);
        QVERIFY(!voice.ready() && voice.canCloud());
        QCOMPARE(setups.size(), 0); // a cloud mode it finds is not a reason to download by itself
        voice.setUp();
        QTRY_COMPARE(setups.size(), 1);
        QCOMPARE(setups.last().first().toString(), QString("superwhisper-local"));

        // Its models there, it only has to change mode.
        write(runtime.filePath("missing"), "");
        voice.setUp();
        QTRY_VERIFY(voice.ready());
        QCOMPARE(voice.language(), QString("it"));
        Intents::Action action = Intents::Unknown;
        connect(&voice, &Voice::actionRequested, this, [&](Intents::Action next, const QString &, const QString &) { action = next; });
        const auto speak = [&] { voice.hold("pad"); QTest::qWait(350); voice.release("pad"); };
        speak();
        QTRY_COMPARE(action, Intents::Home);

        // Back in the cloud behind Couch's back: nothing is handed over.
        mode("cloud\n");
        speak();
        QTRY_VERIFY(!voice.ready());
        QFile heard(runtime.filePath("heard"));
        QVERIFY(heard.open(QIODevice::ReadOnly));
        QCOMPARE(heard.readAll(), QByteArray("offline_lite\n"));

        // Asked for, the cloud is used.
        voice.configure("superwhisper", true);
        QTRY_VERIFY(voice.ready());
        action = Intents::Unknown;
        speak();
        QTRY_COMPARE(action, Intents::Home);
    }

    void omarchySetupIdle()
    {
        // Couch's two zeros go, so Omarchy's own defaults apply again.
        const QByteArray back = OmarchySetup::withIdleBack(R"({"bar": {"position": "bottom"}, "idle": {"lock": 0, "screensaver": 0}, "version": 1})");
        const QJsonObject root = QJsonDocument::fromJson(back).object();
        QVERIFY(!root.contains("idle"));
        QCOMPARE(root.value("bar").toObject().value("position").toString(), QString("bottom"));
        QCOMPARE(root.value("version").toInt(), 1);
        // The user's own times are theirs.
        QVERIFY(OmarchySetup::withIdleBack(R"({"idle": {"lock": 600, "screensaver": 0}})").isEmpty());
        QVERIFY(OmarchySetup::withIdleBack(R"({"idle": {"lock": 0}})").isEmpty());
        QVERIFY(OmarchySetup::withIdleBack("{}").isEmpty());
        QVERIFY(OmarchySetup::withIdleBack("not json").isEmpty());
    }

    void uninstallCommand()
    {
        QCOMPARE(Backend::uninstallScript("/home/a b/it's", 42, false),
                 QByteArray("'/home/a b/it'\\''s/bin/uninstall' --from-couch 42 --keep-data\n"));
        QCOMPARE(Backend::uninstallScript("/c", 7, true), QByteArray("'/c/bin/uninstall' --from-couch 7 --delete-data\n"));
        // The tests are not an installed Couch: nothing to take away.
        QVERIFY(!Updater::removable());
    }

    // bin/uninstall itself, in a home of its own, with stand-ins for the
    // commands that reach the system.
    void uninstallScript_data()
    {
        QTest::addColumn<QString>("option");
        QTest::addColumn<bool>("ownWork");
        QTest::addColumn<bool>("ownService");
        QTest::addColumn<bool>("fromCouch");
        QTest::newRow("keeps the settings") << "--keep-data" << false << false << false;
        QTest::newRow("asks nobody: keeps") << "" << false << false << false;
        QTest::newRow("deletes everything") << "--delete-data" << false << false << false;
        QTest::newRow("from Couch, later") << "--delete-data" << false << false << true;
        QTest::newRow("keeps the user's work") << "--delete-data" << true << true << false;
    }
    void uninstallScript()
    {
        QFETCH(QString, option);
        QFETCH(bool, ownWork);
        QFETCH(bool, ownService);
        QFETCH(bool, fromCouch);
        if (QStandardPaths::findExecutable("git").isEmpty())
            QSKIP("git is not installed");
        QTemporaryDir root;
        const QString home = root.path() + "/home", checkout = home + "/.local/share/couch-for-omarchy";
        const auto put = [](const QString &path, const QByteArray &data, bool program = false) {
            QDir().mkpath(QFileInfo(path).path());
            QFile file(path);
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write(data);
            if (program)
                file.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        };
        for (const char *name : {"sudo", "systemctl", "systemd-run"})
            put(root.path() + "/bin/" + name, "#!/bin/sh\necho \"${0##*/} $*\" >> '" + root.path().toUtf8() + "/log'\n", true);
        put(root.path() + "/bin/pgrep", "#!/bin/sh\nexit 1\n", true);
        const QString unit = home + "/.config/systemd/user/couch.service", program = home + "/.local/bin/couch";
        const QStringList installed{program, home + "/.local/share/applications/couch.desktop",
                                    home + "/.local/share/icons/hicolor/scalable/apps/couch.svg"};
        const QStringList data{home + "/.config/couch/tiles.json", home + "/.local/share/couch/firefox/x", home + "/.cache/couch/x"};
        for (const auto &path : installed + data)
            put(path, "x");
        put(unit, Session::unitText(ownService ? "/elsewhere/couch" : program).toUtf8());
        const QString bystander = home + "/.local/share/applications/other.desktop";
        put(bystander, "x");
        QFile script(QString(SRCDIR) + "/../bin/uninstall");
        QVERIFY(script.open(QIODevice::ReadOnly));
        put(checkout + "/bin/uninstall", script.readAll(), true);

        auto environment = QProcessEnvironment::systemEnvironment();
        for (const char *name : {"XDG_CONFIG_HOME", "XDG_DATA_HOME", "XDG_CACHE_HOME"})
            environment.remove(name);
        environment.insert("HOME", home);
        environment.insert("PATH", root.path() + "/bin:" + environment.value("PATH"));
        const auto run = [&](const QString &command, const QStringList &arguments) {
            QProcess process;
            process.setProcessEnvironment(environment);
            process.setStandardInputFile(QProcess::nullDevice());
            process.setProcessChannelMode(QProcess::MergedChannels);
            process.start(command, arguments);
            process.waitForFinished();
            const QByteArray output = process.readAll();
            if (process.exitCode() != 0)
                qWarning() << command << arguments << output;
            return process.exitCode() == 0;
        };
        const QStringList git{"-C", checkout, "-c", "user.name=t", "-c", "user.email=t@t"};
        QVERIFY(run("git", git + QStringList{"init", "-q"}));
        QVERIFY(run("git", git + QStringList{"add", "."}));
        QVERIFY(run("git", git + QStringList{"commit", "-qm", "x"}));
        QVERIFY(run("git", git + QStringList{"tag", "v0.0.1"}));
        if (ownWork)
            put(checkout + "/mine", "x");

        QStringList arguments = option.isEmpty() ? QStringList() : QStringList{option};
        if (fromCouch)
            arguments << "--from-couch" << "4242";
        QVERIFY(run(checkout + "/bin/uninstall", arguments));

        for (const auto &path : installed)
            QVERIFY2(!QFileInfo::exists(path), qPrintable(path));
        QVERIFY(QFileInfo::exists(bystander));
        QCOMPARE(QFileInfo::exists(unit), ownService);
        QCOMPARE(QFileInfo::exists(checkout), ownWork);
        // From Couch, they go once it has quit.
        for (const auto &path : data)
            QCOMPARE(QFileInfo::exists(path), option != "--delete-data" || fromCouch);
        QFile file(root.path() + "/log");
        const QByteArray log = file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
        QCOMPARE(log.contains("systemctl --user disable"), !ownService);
        QCOMPARE(log.contains("systemd-run"), fromCouch);
        if (fromCouch)
            QVERIFY(log.contains("couch-uninstall 4242 " + home.toUtf8() + "/.config/couch"));
    }

    void updaterVersions()
    {
        QCOMPARE(Updater::tagVersion("v0.2.0"), QString("0.2.0"));
        QCOMPARE(Updater::tagVersion("v10.0.1\n"), QString("10.0.1"));
        QCOMPARE(Updater::tagVersion("0.2.0"), QString());
        QCOMPARE(Updater::tagVersion("v0.2.0-beta"), QString());
        QCOMPARE(Updater::tagVersion("v0.2"), QString());
        QVERIFY(Updater::compareVersions("0.10.0", "0.9.9") > 0);
        QVERIFY(Updater::compareVersions("0.2.0", "0.2.1") < 0);
        QCOMPARE(Updater::compareVersions("1.0.0", "1.0.0"), 0);
    }

    void updaterReleases()
    {
        const QVariantList releases = Updater::parseReleases(R"([
            {"tag_name": "v0.9.0", "name": "", "body": "Old", "published_at": "2026-12-01T10:00:00Z"},
            {"tag_name": "v0.10.0", "name": "Rows", "body": " - Rows\r\n", "published_at": "2026-11-30T10:00:00Z"},
            {"tag_name": "v0.11.0", "name": "Next", "draft": true},
            {"tag_name": "v0.11.0-rc1", "name": "Candidate", "prerelease": true},
            {"tag_name": "nightly", "name": "Nightly"}
        ])");
        QCOMPARE(releases.size(), 2);
        const QVariantMap newest = releases.first().toMap();
        QCOMPARE(newest.value("version").toString(), QString("0.10.0"));
        QCOMPARE(newest.value("name").toString(), QString("Rows"));
        QCOMPARE(newest.value("notes").toString(), QString("- Rows"));
        QVERIFY(newest.value("date").toDate().isValid());
        QCOMPARE(releases.last().toMap().value("name").toString(), QString("0.9.0"));
        QVERIFY(Updater::parseReleases("not json").isEmpty());
        // Debug's played update: sample releases, then the real list again.
        Updater updater;
        updater.startDemo();
        QCOMPARE(updater.demoVersion(), QString("0.2.0"));
        QCOMPARE(updater.releases().size(), 2);
        QVERIFY(!updater.notes("0.2.0").isEmpty());
        updater.endDemo();
        QVERIFY(updater.demoVersion().isEmpty());
        QVERIFY(updater.releases().isEmpty());
        QVERIFY(Updater::parseReleases(R"({"message": "Not Found"})").isEmpty());
    }

    void defaultWebEngine()
    {
        QTemporaryDir dir;
        QCOMPARE(Tiles::defaultEngine({dir.path()}), QString("chromium"));
        QFile firefox(dir.filePath("firefox"));
        QVERIFY(firefox.open(QIODevice::WriteOnly));
        firefox.close();
        firefox.setPermissions(QFile::ReadOwner | QFile::ExeOwner);
        QCOMPARE(Tiles::defaultEngine({dir.path()}), QString("firefox"));
        // A choice once made is kept.
        QCOMPARE(Tiles::parseSettings(R"({"webEngine": "chromium"})").webEngine, QString("chromium"));
    }

    void webSocketFrames()
    {
        // The example in RFC 6455, section 1.3.
        QCOMPARE(WebSocket::acceptKey("dGhlIHNhbXBsZSBub25jZQ=="), QByteArray("s3pPLMBiTxaQ9kYGzzhZRbK+xOo="));
        for (const int size : {5, 200, 70000}) {
            const QByteArray payload(size, 'x');
            const QByteArray frame = WebSocket::frame(0x1, payload, QByteArray("\x01\x02\x03\x04", 4));
            QVERIFY(quint8(frame.at(1)) & 0x80); // masked, as a client must
            int opcode = 0, consumed = 0;
            bool final = false;
            QByteArray out;
            QVERIFY(WebSocket::parseFrame(frame, &opcode, &final, &out, &consumed));
            QCOMPARE(opcode, 1);
            QVERIFY(final);
            QCOMPARE(out, payload);
            QCOMPARE(consumed, frame.size());
            QVERIFY(!WebSocket::parseFrame(frame.left(frame.size() - 1), &opcode, &final, &out, &consumed));
        }
        // A server frame is not masked.
        int opcode = 0, consumed = 0;
        bool final = false;
        QByteArray out;
        QVERIFY(WebSocket::parseFrame(QByteArray("\x81\x02hi", 4), &opcode, &final, &out, &consumed));
        QCOMPARE(out, QByteArray("hi"));
        QCOMPARE(consumed, 4);
    }

    void samsungMessages()
    {
        const QJsonObject key = QJsonDocument::fromJson(SamsungTv::keyMessage("KEY_VOLUP")).object();
        QCOMPARE(key.value("method").toString(), QString("ms.remote.control"));
        QCOMPARE(key.value("params").toObject().value("DataOfCmd").toString(), QString("KEY_VOLUP"));
        QCOMPARE(key.value("params").toObject().value("Cmd").toString(), QString("Click"));
        QCOMPARE(SamsungTv::channelPath(""), QString("/api/v2/channels/samsung.remote.control?name=Q291Y2g="));
        QCOMPARE(SamsungTv::channelPath("123"), QString("/api/v2/channels/samsung.remote.control?name=Q291Y2g=&token=123"));
        QCOMPARE(SamsungTv::remoteKeyName("back"), QString("KEY_RETURN"));
        QCOMPARE(SamsungTv::remoteKeyName("nope"), QString());
        QCOMPARE(SamsungTv::remoteKeyName("channelup"), QString("KEY_CHUP"));
        QCOMPARE(SamsungTv::remoteKeyName("7"), QString("KEY_7"));
        QCOMPARE(TvControl::keyName(Qt::Key_Back), QString("back"));
        QCOMPARE(TvControl::keyName(Qt::Key_Select), QString("ok"));
        QCOMPARE(TvControl::keyName(Qt::Key_7), QString("7"));
        QCOMPARE(TvControl::keyName(0, 0x10081201), QString("1"));
        QCOMPARE(TvControl::keyName(0, 0x10081192), QString("channelup"));
        // Couch's own ways back to the PC never go to the TV.
        QCOMPARE(TvControl::keyName(Qt::Key_Escape), QString());
        QCOMPARE(TvControl::keyName(Qt::Key_HomePage), QString());
        const QJsonObject event = QJsonDocument::fromJson(R"({"event":"ed.installedApp.get","data":{"data":[
            {"appId":"3201907018807","app_type":2,"name":"Netflix","icon":"/opt/netflix.png"},
            {"appId":"","name":"Broken"}]}})").object();
        const QVariantList apps = SamsungTv::parseApps(event);
        QCOMPARE(apps.size(), 1);
        QCOMPARE(apps.at(0).toMap().value("id").toString(), QString("3201907018807"));
        QCOMPARE(apps.at(0).toMap().value("name").toString(), QString("Netflix"));
        QCOMPARE(apps.at(0).toMap().value("type").toInt(), 2);
        // Newer TVs answer one app at a time.
        const QVariantMap prime = SamsungTv::appFromRest(
            "{\"id\":\"3201910019365\",\"name\":\"Prime Video\",\"running\":false,\"visible\":false}");
        QCOMPARE(prime.value("id").toString(), QString("3201910019365"));
        QCOMPARE(prime.value("name").toString(), QString("Prime Video"));
        QVERIFY(SamsungTv::appFromRest("{\"code\":404,\"message\":\"Not found error.\",\"status\":404}").isEmpty());
        QVERIFY(SamsungTv::knownAppIds().contains("3201907018807"));

        // The quick-settings channel: the request wraps its own JSON, and the
        // home screen's tiles come back with web apps by their Tizen id.
        const QJsonObject request = QJsonDocument::fromJson(SamsungTv::tilesRequest("get.apptiles", {})).object();
        QCOMPARE(request.value("params").toObject().value("event").toString(), QString("/sec/tv/appdata/mobilebff"));
        const QJsonObject inner = QJsonDocument::fromJson(
            request.value("params").toObject().value("data").toString().toUtf8()).object();
        QCOMPARE(inner.value("id").toString(), QString("get.apptiles"));
        QCOMPARE(inner.value("version").toString(), QString("0.2"));
        const QJsonObject tiles{{"version", "0.1"}, {"id", "get.apptiles"}, {"seqId", "1"},
            {"response", QJsonArray{
                QJsonObject{{"appId", "d/webapp@3201907018807"}, {"title", "Netflix"}},
                QJsonObject{{"appId", "s/livetv@TVPLUS"}, {"title", "Samsung TV Plus"}},
                QJsonObject{{"appId", "s/source.layer.hdmi@HDMI1"}, {"title", "HDMI 1"}},
                QJsonObject{{"appId", "d/webapp@111399002034"}, {"title", ""}}}}};
        const QByteArray message = QJsonDocument(QJsonObject{{"event", "/sec/tv/appdata/mobilebff"},
            {"data", QString::fromUtf8(QJsonDocument(tiles).toJson(QJsonDocument::Compact))}}).toJson();
        const QVariantList homeApps = SamsungTv::parseTiles(message);
        QCOMPARE(homeApps.size(), 2);
        QCOMPARE(homeApps.at(0).toMap().value("id").toString(), QString("3201907018807"));
        QCOMPARE(homeApps.at(1).toMap().value("id").toString(), QString("s/livetv@TVPLUS"));
        QVERIFY(SamsungTv::parseTiles("{\"event\":\"ms.channel.ready\"}").isEmpty());

        // The input on screen, as the TV names it, and its HDMI number.
        const QJsonObject sources{{"id", "get.extsources"}, {"response", QJsonArray{
            QJsonObject{{"sourceId", "s/source.layer.tv@TV"}, {"currentSource", "False"}},
            QJsonObject{{"sourceId", "s/source.layer.hdmi@HDMI2/1"}, {"currentSource", "True"}}}}};
        const QByteArray sourcesMessage = QJsonDocument(QJsonObject{{"event", "/sec/tv/appdata/mobilebff"},
            {"data", QString::fromUtf8(QJsonDocument(sources).toJson(QJsonDocument::Compact))}}).toJson();
        QCOMPARE(SamsungTv::currentSourceFrom(sourcesMessage), QString("s/source.layer.hdmi@HDMI2/1"));
        QCOMPARE(TvControl::hdmiFromSource("s/source.layer.hdmi@HDMI2/1"), 2);
        QCOMPARE(TvControl::hdmiFromSource("s/source.layer.hdmi@HDMI4"), 4);
        QCOMPARE(TvControl::hdmiFromSource("s/source.layer.tv@TV"), 0);
    }

    void pcInputFromTheCable()
    {
        // A screen's EDID, with a video block before HDMI's own data.
        const auto screen = [](const QByteArray &maker, int address) {
            QByteArray edid(256, '\0');
            edid.replace(8, 2, maker);
            edid[126] = 1;
            const QByteArray data = QByteArray("\x42\x10\x1f", 3) + QByteArray("\x65\x03\x0c\x00", 4)
                                  + char(address) + QByteArray("\x00", 1);
            edid[128] = 0x02;
            edid[130] = char(4 + data.size());
            edid.replace(132, data.size(), data);
            return edid;
        };
        const QByteArray samsung("\x4c\x2d", 2), lg("\x1e\x6d", 2);
        QCOMPARE(TvControl::hdmiFromEdid(screen(samsung, 0x40)), 4);
        QCOMPARE(TvControl::hdmiFromEdid(screen(samsung, 0x21)), 2); // through a receiver
        QCOMPARE(TvControl::hdmiFromEdid(screen(samsung, 0x00)), 0);
        QCOMPARE(TvControl::hdmiFromEdid(screen(samsung, 0xf0)), 0);
        QCOMPARE(TvControl::hdmiFromEdid(screen(samsung, 0x40).left(128)), 0); // a laptop's own screen
        QCOMPARE(TvControl::hdmiFromEdid(screen(samsung, 0x40).left(140)), 0);
        QCOMPARE(TvControl::hdmiFromEdid({}), 0);
        QByteArray broken = screen(samsung, 0x40);
        broken[132] = char(0x7f); // longer than what holds it
        QCOMPARE(TvControl::hdmiFromEdid(broken), 0);

        const QList<QPair<QString, QByteArray>> screens{
            {"eDP-1", QByteArray(128, '\0')}, {"DP-2", screen(samsung, 0x40)}, {"HDMI-A-1", screen(lg, 0x10)}};
        QCOMPARE(TvControl::hdmiFromScreens(screens, "DP-2", "samsung"), 4);
        QCOMPARE(TvControl::hdmiFromScreens(screens, "eDP-1", "samsung"), 4);
        QCOMPARE(TvControl::hdmiFromScreens(screens, "DP-2", "lg"), 1);
        QCOMPARE(TvControl::hdmiFromScreens(screens, "HDMI-A-1", "roku"), 1);
        QCOMPARE(TvControl::hdmiFromScreens(screens, "eDP-1", "roku"), 0); // either could be it
    }

    void cecRemoteKeys()
    {
        QCOMPARE(Cec::keyFromLine("DEBUG:   [   12345]\tkey pressed: select (0) current(0) duration(0)"), QString("ok"));
        QCOMPARE(Cec::keyFromLine("DEBUG:   [   12346]\tkey pressed: root menu (9) current(9) duration(0)"), QString("home"));
        QCOMPARE(Cec::keyFromLine("DEBUG:   [   12347]\tkey pressed: exit (d) current(d) duration(0)"), QString("back"));
        QCOMPARE(Cec::keyFromLine("DEBUG:   [   12348]\tkey pressed: left (3) current(3) duration(0)"), QString("left"));
        QCOMPARE(Cec::keyFromLine("DEBUG:   [   12349]\tkey released: left (3) duration(300)"), QString());
        QCOMPARE(Cec::keyFromLine("DEBUG:   [   12350]\tkey pressed: F1 (blue) (71) current(71) duration(0)"), QString());
    }

    void tvDiscoveryAndWake()
    {
        QCOMPARE(TvControl::brandFromSsdp("HTTP/1.1 200 OK\r\nST: roku:ecp\r\nLOCATION: http://192.168.1.5:8060/\r\n"), QString("roku"));
        QCOMPARE(TvControl::brandFromSsdp("HTTP/1.1 200 OK\r\nST: urn:samsung.com:device:RemoteControlReceiver:1\r\n"), QString("samsung"));
        QCOMPARE(TvControl::brandFromSsdp("HTTP/1.1 200 OK\r\nSERVER: WebOS/4.1.0 UPnP/1.0\r\nST: urn:lge-com:service:webos-second-screen:1\r\n"), QString("lg"));
        QCOMPARE(TvControl::brandFromSsdp("HTTP/1.1 200 OK\r\nSERVER: Linux/4.9 UPnP/1.0 Android/12\r\nST: urn:dial-multiscreen-org:service:dial:1\r\n"), QString("androidtv"));
        QCOMPARE(TvControl::brandFromSsdp("HTTP/1.1 200 OK\r\nSERVER: Linux UPnP/1.0 router\r\nST: upnp:rootdevice\r\n"), QString());

        // The direct look covers the /24 around this machine, without itself.
        const QStringList hosts = TvControl::lanHosts("10.13.17.66", 24);
        QCOMPARE(hosts.size(), 253);
        QCOMPARE(hosts.first(), QString("10.13.17.1"));
        QCOMPARE(hosts.last(), QString("10.13.17.254"));
        QVERIFY(!hosts.contains("10.13.17.66"));
        QCOMPARE(TvControl::lanHosts("10.1.2.3", 16).size(), 253);
        QCOMPARE(TvControl::lanHosts("192.168.1.10", 30), QStringList({"192.168.1.9"}));
        QVERIFY(TvControl::lanHosts("192.168.1.10", 32).isEmpty());

        const QByteArray tv = "{\"device\":{\"type\":\"Samsung SmartTV\",\"name\":\"Tv\",\"modelName\":\"QE43Q60DAUXZT\"}}";
        QCOMPARE(TvControl::identifyTv(8001, tv).value("label").toString(), QString("Tv QE43Q60DAUXZT"));
        QCOMPARE(TvControl::identifyTv(8001, tv).value("brand").toString(), QString("samsung"));
        const QByteArray bar = "{\"device\":{\"type\":\"Samsung SmartTV\",\"name\":\"Q-Series Soundbar\",\"modelName\":\"\"}}";
        QCOMPARE(TvControl::identifyTv(8001, bar).value("label").toString(), QString("Q-Series Soundbar"));
        QVERIFY(TvControl::identifyTv(8001, "{\"device\":{\"type\":\"router\"}}").isEmpty());
        const QByteArray roku = "<device-info><model-name>Roku Express</model-name><user-device-name>Bedroom</user-device-name></device-info>";
        QCOMPARE(TvControl::identifyTv(8060, roku).value("label").toString(), QString("Bedroom"));
        QVERIFY(TvControl::identifyTv(8060, "<html>").isEmpty());

        const QByteArray packet = TvControl::magicPacket("AA:bb:cc:00:11:22");
        QCOMPARE(packet.size(), 102);
        QCOMPARE(packet.left(6), QByteArray(6, char(0xff)));
        QCOMPARE(packet.mid(6, 6), QByteArray::fromHex("aabbcc001122"));
        QCOMPARE(packet.right(6), QByteArray::fromHex("aabbcc001122"));
        QVERIFY(TvControl::magicPacket("nonsense").isEmpty());

        const QByteArray arp = "IP address       HW type     Flags       HW address            Mask     Device\n"
                               "192.168.1.20     0x1         0x2         A4:30:7A:11:22:33     *        wlan0\n"
                               "192.168.1.21     0x1         0x0         00:00:00:00:00:00     *        wlan0\n";
        QCOMPARE(TvControl::macFromArp(arp, "192.168.1.20"), QString("a4:30:7a:11:22:33"));
        QCOMPARE(TvControl::macFromArp(arp, "192.168.1.21"), QString());
        QCOMPARE(TvControl::macFromArp(arp, "192.168.1.2"), QString());
    }

    void androidTvProtocol()
    {
        QCOMPARE(AndroidTv::varint(0), QByteArray("\x00", 1));
        QCOMPARE(AndroidTv::varint(300), QByteArray("\xac\x02", 2));
        int at = 0;
        quint64 value = 0;
        QVERIFY(AndroidTv::readVarint(AndroidTv::varint(1234567), &at, &value));
        QCOMPARE(value, quint64(1234567));
        // A key press: RemoteKeyInject { key_code = 24, direction = SHORT }.
        const QByteArray inject = AndroidTv::field(10, AndroidTv::field(1, 24) + AndroidTv::field(2, 3));
        QCOMPARE(inject, QByteArray::fromHex("520408181003"));
        const auto fields = AndroidTv::parse(inject);
        QCOMPARE(fields.size(), 1);
        QCOMPARE(fields.at(0).number, 10);
        QVERIFY(fields.at(0).isBytes);
        const auto inner = AndroidTv::parse(fields.at(0).bytes);
        QCOMPARE(inner.size(), 2);
        QCOMPARE(inner.at(0).value, quint64(24));
        QCOMPARE(inner.at(1).value, quint64(3));
        QByteArray buffer = AndroidTv::varint(inject.size()) + inject + QByteArray("\x05", 1);
        QByteArray message;
        QVERIFY(AndroidTv::takeMessage(&buffer, &message));
        QCOMPARE(message, inject);
        QVERIFY(!AndroidTv::takeMessage(&buffer, &message)); // a partial one waits
        QCOMPARE(buffer.size(), 1);

        const QByteArray client = QSslCertificate(QByteArray(
            "-----BEGIN CERTIFICATE-----\n"
            "MIICADCCAWmgAwIBAgIUcNbH4tYIRPPbitxAFAute3oyAVAwDQYJKoZIhvcNAQEL\n"
            "BQAwETEPMA0GA1UEAwwGY2xpZW50MCAXDTI2MTEyODEwMzMzNloYDzIxMjYxMTA0\n"
            "MTAzMzM2WjARMQ8wDQYDVQQDDAZjbGllbnQwgZ8wDQYJKoZIhvcNAQEBBQADgY0A\n"
            "MIGJAoGBAM9dfqhvmL/Mdy7dD0lcu08AQVct++ss7ys2euA2m/OrJ8KYKMclhNG5\n"
            "vln0ITDGjT2eJoFpYMrZ3YDaEd35raQYmu1iRcDt46uB072HF9d8dNnl91ewP4RV\n"
            "PBOvUumYZ0tCSzI4mdU5P+FHz5636qtRTW4pbSz59Qi874Mwx53XAgMBAAGjUzBR\n"
            "MB0GA1UdDgQWBBQfz/2aXqUkPBvqcWMiFBj7owlewjAfBgNVHSMEGDAWgBQfz/2a\n"
            "XqUkPBvqcWMiFBj7owlewjAPBgNVHRMBAf8EBTADAQH/MA0GCSqGSIb3DQEBCwUA\n"
            "A4GBAD/AThqSinNnAbshr5nxetA137jbmGYIM7vKPhSKQGczOf9Dh82wPx/8Zxob\n"
            "xGYbSrh3kb191STBGjra0wdeJ4YtHuEHzSeaCI3VVKe6DlIIeN4HVkOS6aIktgkv\n"
            "LQmvWOCOp+Vx4CzLXqmDqAGqy8lyUhIcYV0ERSafSG1vbFyZ\n"
            "-----END CERTIFICATE-----\n"), QSsl::Pem).toDer();
        const QByteArray server = QSslCertificate(QByteArray(
            "-----BEGIN CERTIFICATE-----\n"
            "MIICADCCAWmgAwIBAgIUVAajZY6oVk31r59En2aBlcae7DcwDQYJKoZIhvcNAQEL\n"
            "BQAwETEPMA0GA1UEAwwGc2VydmVyMCAXDTI2MTEyODEwMzMzNloYDzIxMjYxMTA0\n"
            "MTAzMzM2WjARMQ8wDQYDVQQDDAZzZXJ2ZXIwgZ8wDQYJKoZIhvcNAQEBBQADgY0A\n"
            "MIGJAoGBAJZ7KSQ4/wgVd9HcQsc6BoAkHqzOnVrGnA7UIXNdstvVACocxfQJtLS7\n"
            "6AWDTl8bPQpnKUznkptWhFiYyemnEo3gH/o8ORei2TyrBo38G+rKRP+3rolVXMDs\n"
            "PbEtcIqWZIT/HJPVNnZ9qj1IRxqG+mQ77i9HHch5HbzPimjLIzjNAgMBAAGjUzBR\n"
            "MB0GA1UdDgQWBBRUkmQdCnd2qEPp3oKcUf/By20GyzAfBgNVHSMEGDAWgBRUkmQd\n"
            "Cnd2qEPp3oKcUf/By20GyzAPBgNVHRMBAf8EBTADAQH/MA0GCSqGSIb3DQEBCwUA\n"
            "A4GBAFskMY26iDFwtwcEKlvvwY390itZSwadcaOiTeuDmkX/I/9tAt3us1e80n+d\n"
            "Gc8VzrYVykuYcevqr0PQ02Gi6ikj6n1RIWhc4BAjA3v5ro9Ye+FA8cjKHohx/E8u\n"
            "+uxKl8gsvn8tKy1hHAFmCa5RlaAGf2CaDxES2afj14Us8PBj\n"
            "-----END CERTIFICATE-----\n"), QSsl::Pem).toDer();
        QByteArray modulus, exponent;
        QVERIFY(AndroidTv::rsaNumbers(client, &modulus, &exponent));
        QCOMPARE(modulus.size(), 128);
        QCOMPARE(exponent, QByteArray::fromHex("010001"));
        // Worked out separately with openssl and Python's hashlib.
        QCOMPARE(AndroidTv::pairingSecret(client, server, "E20000").toHex(),
                 QByteArray("e26a86402dc8ebb43004d0cea3efa9152e3ff5b038069c7cbf24d8d92505bc6f"));
        QVERIFY(AndroidTv::pairingSecret(client, server, "E30000").isEmpty()); // a typo
        QVERIFY(AndroidTv::pairingSecret(client, server, "E2000").isEmpty());
    }
private:
    static void write(const QString &path, const QByteArray &contents)
    {
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(contents);
    }

};

QTEST_MAIN(CouchTests)
#include "couch_tests.moc"
