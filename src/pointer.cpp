#include "pointer.h"

#include <algorithm>
#include <cmath>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <linux/uinput.h>
#include <sys/ioctl.h>
#include <unistd.h>

namespace {
constexpr int buttons[] = {BTN_LEFT, BTN_RIGHT, BTN_MIDDLE};
}

Pointer::~Pointer() {
    close();
}

void Pointer::close() {
    if (m_fd >= 0) {
        ::ioctl(m_fd, UI_DEV_DESTROY);
        ::close(m_fd);
        m_fd = -1;
    }
    std::fill(std::begin(m_pressed), std::end(m_pressed), false);
    m_wheelX = m_wheelY = 0;
}

bool Pointer::open() {
    if (m_fd >= 0)
        return true;
    const int fd = ::open("/dev/uinput", O_WRONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0)
        return false;
    bool ready = ::ioctl(fd, UI_SET_EVBIT, EV_REL) == 0 && ::ioctl(fd, UI_SET_EVBIT, EV_KEY) == 0;
    for (int code : {REL_X, REL_Y, REL_WHEEL, REL_HWHEEL, REL_WHEEL_HI_RES, REL_HWHEEL_HI_RES})
        ready = ready && ::ioctl(fd, UI_SET_RELBIT, code) == 0;
    for (int code : buttons)
        ready = ready && ::ioctl(fd, UI_SET_KEYBIT, code) == 0;
    uinput_setup setup{};
    std::strcpy(setup.name, "Couch virtual mouse");
    setup.id.bustype = BUS_VIRTUAL;
    if (!ready || ::ioctl(fd, UI_DEV_SETUP, &setup) < 0 || ::ioctl(fd, UI_DEV_CREATE) < 0) {
        ::close(fd);
        return false;
    }
    m_fd = fd;
    return true;
}

bool Pointer::send(const QList<Event> &events) {
    if (events.isEmpty())
        return true;
    if (m_fd < 0)
        return false;
    QList<input_event> frame;
    for (const auto &event : events) {
        input_event input{};
        input.type = event.type;
        input.code = event.code;
        input.value = event.value;
        frame.append(input);
    }
    input_event sync{};
    sync.type = EV_SYN;
    sync.code = SYN_REPORT;
    frame.append(sync);
    qsizetype sent = 0;
    int retries = 3;
    while (sent < frame.size()) {
        const auto bytes = ::write(m_fd, frame.constData() + sent, (frame.size() - sent) * sizeof(input_event));
        if (bytes < 0 && (errno == EINTR || errno == EAGAIN) && retries-- > 0)
            continue;
        if (bytes <= 0 || bytes % sizeof(input_event) != 0) {
            // Removing the virtual device also releases buttons held by clients.
            close();
            return false;
        }
        sent += bytes / sizeof(input_event);
    }
    return true;
}

void Pointer::move(int dx, int dy) {
    QList<Event> events;
    if (dx) events.append({EV_REL, REL_X, dx});
    if (dy) events.append({EV_REL, REL_Y, dy});
    send(events);
}

void Pointer::button(Button which, bool pressed) {
    if (m_pressed[which] == pressed)
        return;
    if (send({{EV_KEY, buttons[which], pressed}}))
        m_pressed[which] = pressed;
}

void Pointer::releaseButtons() {
    for (int i = Left; i <= Middle; ++i)
        button(Button(i), false);
    m_wheelX = m_wheelY = 0;
}

void Pointer::scroll(int dx, int dy) {
    QList<Event> events;
    auto wheel = [&events](int delta, int &remainder, int highRes, int legacy) {
        if (!delta)
            return;
        events.append({EV_REL, highRes, delta});
        remainder += delta;
        if (const int detents = remainder / 120)
            events.append({EV_REL, legacy, detents});
        remainder %= 120;
    };
    wheel(dx, m_wheelX, REL_HWHEEL_HI_RES, REL_HWHEEL);
    wheel(dy, m_wheelY, REL_WHEEL_HI_RES, REL_WHEEL);
    if (!send(events))
        m_wheelX = m_wheelY = 0;
}

double Pointer::normalize(int value, int minimum, int maximum) {
    if (maximum <= minimum)
        return 0;
    return std::clamp(2.0 * (double(value) - minimum) / (double(maximum) - minimum) - 1.0, -1.0, 1.0);
}

double Pointer::velocity(double axis) {
    constexpr double deadZone = 0.18;
    const double magnitude = std::clamp((std::abs(axis) - deadZone) / (1.0 - deadZone), 0.0, 1.0);
    return std::copysign(magnitude * magnitude, axis);
}
