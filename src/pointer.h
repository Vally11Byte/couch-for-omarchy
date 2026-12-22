#pragma once

#include <QList>

// Mouse mode's pointer: a virtual mouse made through uinput, so the
// controller can point, click, and scroll in any app, Wayland or not.
// Created on first use; the package's udev rule gives the seat's user
// access to /dev/uinput.
class Pointer {
public:
    enum Button { Left, Right, Middle };

    Pointer() = default;
    ~Pointer();
    Pointer(const Pointer &) = delete;
    Pointer &operator=(const Pointer &) = delete;
    bool open();
    bool isOpen() const { return m_fd >= 0; }
    void move(int dx, int dy);
    void button(Button which, bool pressed);
    void scroll(int dx, int dy);
    void releaseButtons();

    static double normalize(int value, int minimum, int maximum);
    static double velocity(double axis);

private:
    struct Event { int type, code, value; };
    void close();
    bool send(const QList<Event> &events);

    int m_fd = -1;
    int m_wheelX = 0, m_wheelY = 0;
    bool m_pressed[3]{};
};
