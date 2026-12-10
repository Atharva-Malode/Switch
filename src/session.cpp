// session.cpp - see session.h.
#include "session.h"

#include <cmath>
#include <iostream>

using proto::Edge;
using proto::Msg;

// 0..1 -> 0..65535 for the wire.
static uint16_t toAlong(double f) {
    if (f < 0) f = 0;
    if (f > 1) f = 1;
    return (uint16_t)std::lround(f * 65535.0);
}

bool InputSession::handle(const proto::Message& m, bool fromDatagram) {
    // The first message on the stream must be Hello with our version. Datagrams can
    // race ahead of it, so input before Hello is simply ignored rather than fatal.
    if (m.type == Msg::Hello) {
        if (m.version != proto::kVersion) {
            std::cerr << "[server] client speaks protocol v" << m.version << ", we speak v"
                      << proto::kVersion << "\n";
            return false;
        }
        helloSeen_ = true;
        return true;
    }
    if (!helloSeen_) return true;

    switch (m.type) {
    case Msg::Motion:
        applyMotion(m.seq, m.totalX, m.totalY);
        break;

    case Msg::Button:
        // Move first, so the click lands where the Mac user saw the pointer.
        applyMotion(m.seq, m.totalX, m.totalY);
        if (active_) {
            buttonsDown_[m.button] = m.down;
            sink_.button((proto::Button)m.button, m.down);
        }
        break;

    case Msg::Wheel:
        if (active_) sink_.wheel(m.wheelX, m.wheelY);
        break;

    case Msg::Key:
        if (active_) sink_.key(m.hid, m.down);
        break;

    case Msg::Enter:
        active_ = true;
        returnEdge_ = m.edge;
        if (m.along != proto::kNoPosition && m.edge != Edge::None)
            sink_.moveToEdge(m.edge, m.along / 65535.0);
        std::cout << "[server] control is on Windows\n";
        break;

    case Msg::Exit:
        if (active_) std::cout << "[server] control is back on the Mac\n";
        deactivate();
        break;

    case Msg::Ping:
        reply_(proto::pong(m.pingId, m.timestamp), fromDatagram);
        break;

    default:
        break;  // server-to-client types: ignore
    }
    return true;
}

void InputSession::applyMotion(uint32_t seq, int32_t x, int32_t y) {
    int32_t dx = 0, dy = 0;
    // Always update the totals, even while inactive: otherwise the first move after
    // Enter would apply everything the mouse did on the Mac in the meantime.
    if (!motion_.update(seq, x, y, dx, dy)) return;  // stale or duplicate sample
    if (!active_ || (dx == 0 && dy == 0)) return;

    sink_.moveBy(dx, dy);

    // Edge return: the cursor is pinned on the edge facing the Mac and the user keeps
    // pushing that way. Not while a button is held, so drags near the edge don't switch.
    if (returnEdge_ == Edge::None || anyButtonDown()) return;
    double fx = 0, fy = 0;
    sink_.cursorPosition(fx, fy);
    bool leaving = false;
    double along = 0;
    switch (returnEdge_) {
    case Edge::Left: leaving = fx <= 0.0 && dx < 0; along = fy; break;
    case Edge::Right: leaving = fx >= 1.0 && dx > 0; along = fy; break;
    case Edge::Top: leaving = fy <= 0.0 && dy < 0; along = fx; break;
    case Edge::Bottom: leaving = fy >= 1.0 && dy > 0; along = fx; break;
    case Edge::None: break;
    }
    if (leaving) {
        std::cout << "[server] cursor reached the Mac's edge, handing control back\n";
        deactivate();
        reply_(proto::leave(toAlong(along)), false);
    }
}

bool InputSession::anyButtonDown() const {
    for (bool down : buttonsDown_)
        if (down) return true;
    return false;
}

void InputSession::deactivate() {
    active_ = false;
    for (bool& down : buttonsDown_) down = false;
    sink_.releaseAll();
}

void InputSession::disconnected() { deactivate(); }
