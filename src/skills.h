#pragma once

class Assistant;
class Backend;
class Controls;
class Drives;
class QString;
class Rows;
class Session;
class Speaker;
class System;
class TvControl;
class Updater;
class Voice;
class Watching;

// Everything the assistant can do in Couch, screen by screen, setting by
// setting. What the panel and the menus gain belongs here too.
struct Skills {
    Backend &backend;
    System &system;
    Session &session;
    TvControl &tv;
    Voice &voice;
    Speaker &speaker;
    Assistant &assistant;
    Drives &drives;
    Updater &updater;
    Rows &rows;
    Watching &watching;

    void teach(Controls &controls) const;
    // How Couch is used, for the questions about it, in English.
    static QString manual();
};
