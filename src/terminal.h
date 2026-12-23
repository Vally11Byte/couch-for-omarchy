#pragma once

#include <QString>

// What Couch needs to know about the jobs it runs in Omarchy's terminal,
// which a person on the sofa sees with only a remote in hand.
namespace Terminal {
// The command as the terminal runs it: it writes down which terminal it is
// in, and the window closes by itself when all went well. After a failure
// Omarchy's own message stays, to be read.
QString job(const QString &command, const QString &ttyFile);
// Whether sudo waits for a password there, given the file job() wrote.
bool asksPassword(const QString &ttyFile);
// The part of it that reads the processes: a sudo on that terminal with
// nothing running under it yet. Once let in, sudo has the command as its child.
bool sudoWaits(const QString &proc, int terminal);
}
