#pragma once

#include <QByteArray>
#include <QString>
#include <QStringList>

// What earlier Couches changed in Omarchy and Couch takes back: a Hyprland
// file of its own with the line loading it, the remote's keys in the user's
// bindings.lua, and Omarchy's idle lock and screensaver. Couch now gives
// Hyprland its rules at run time (Hyprland::rulesLua). Only text here, for
// tests; the Backend reads and writes the files.
namespace OmarchySetup {

// couch.lua without what Couch wrote in it, for whatever program path; what
// the user added stays.
QString withoutCouchRules(const QString &couchLua);
// Whether a Lua file has nothing left but comments and blank lines.
bool onlyComments(const QString &lua);
// hyprland.lua without the line that loaded couch.lua.
QString withoutCouchFile(const QString &hyprlandLua);
// Couch's first run once turned Omarchy's idle lock and screensaver off for
// good, desktop included. shell.json with the two back to Omarchy's own
// defaults, when both are still the 0 Couch wrote; empty otherwise.
QByteArray withIdleBack(const QByteArray &shellJson);

} // namespace OmarchySetup
