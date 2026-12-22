#include "omarchysetup.h"

#include "hyprland.h"

#include <QJsonDocument>
#include <QJsonObject>

#include <QRegularExpression>

namespace {

// The same form Omarchy uses for the Look panel's file.
const char *const loadLine = R"(require("default.hypr.require_optional").module("hypr.couch"))";

} // namespace

namespace OmarchySetup {

QString withoutCouchRules(const QString &couchLua) {
    QString text = Hyprland::withoutRemoteKeys(couchLua);
    // The window rule, Super + Alt + T with whatever program path, and the
    // blur behind the panels; their comments go with the rest below.
    static const QRegularExpression rules(
        "^(?:o\\.window\\(\"couch\", \\{ workspace = \"name:couch silent\", fullscreen = true \\}\\)"
        "|o\\.bind\\(\"SUPER \\+ ALT \\+ T\", \"Couch\", \"[^\"\\n]*\"\\)"
        "|hl\\.layer_rule\\(\\{ match = \\{ namespace = \"\\^couch-\\(panel\\|keyboard\\|mouse\\|voice\\)\\$\" \\}, blur = true, ignore_alpha = 0\\.5 \\}\\))\\n",
        QRegularExpression::MultilineOption);
    text.remove(rules);
    return text;
}

bool onlyComments(const QString &lua) {
    for (const auto &line : lua.split('\n')) {
        const QString code = line.trimmed();
        if (!code.isEmpty() && !code.startsWith("--"))
            return false;
    }
    return true;
}

QString withoutCouchFile(const QString &hyprlandLua) {
    QString text = hyprlandLua;
    text.remove("\n-- Couch's window rule and shortcut (hypr/couch.lua).\n" + QString(loadLine) + '\n');
    text.remove(QString(loadLine) + '\n');
    return text;
}

QByteArray withIdleBack(const QByteArray &shellJson) {
    const QJsonDocument document = QJsonDocument::fromJson(shellJson);
    if (!document.isObject())
        return {};
    QJsonObject root = document.object();
    QJsonObject idle = root.value("idle").toObject();
    // Both at 0 is what Couch wrote; anything else is the user's own.
    if (!idle.contains("lock") || !idle.contains("screensaver") || idle.value("lock").toDouble(-1) != 0
        || idle.value("screensaver").toDouble(-1) != 0)
        return {};
    idle.remove("lock");
    idle.remove("screensaver");
    if (idle.isEmpty())
        root.remove("idle");
    else
        root.insert("idle", idle);
    return QJsonDocument(root).toJson(QJsonDocument::Indented);
}

} // namespace OmarchySetup
