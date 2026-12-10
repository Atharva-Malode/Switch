// controller.cpp - see controller.h.
#include "controller.h"

#include "input/keymap.h"

#include <cmath>
#include <iostream>

using proto::Edge;

Edge opposite(Edge e) {
    switch (e) {
    case Edge::Left: return Edge::Right;
    case Edge::Right: return Edge::Left;
    case Edge::Top: return Edge::Bottom;
    case Edge::Bottom: return Edge::Top;
    case Edge::None: return Edge::None;
    }
    return Edge::None;
}

Controller::Controller(MessageSender& out, const ControllerOptions& options)
    : out_(out), options_(options), motion_(options.speed) {}

bool Controller::active() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return active_;
}

bool Controller::onMotion(double dx, double dy) {
    std::lock_guard<std::mutex> lock(mutex_);
    // Totals keep counting while inactive too; the server skips those moves but
    // needs the numbering to continue (see InputSession::applyMotion).
    proto::Message m = motion_.add(dx, dy);
    if (!active_) return false;
    out_.sendUnreliable(m);
    lastMotion_ = Clock::now();
    syncPending_ = true;
    return true;
}

bool Controller::onButton(proto::Button b, bool down) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!active_) return false;
    // Carries the current totals: the server moves the cursor there before clicking.
    out_.sendReliable(proto::button(motion_.seq(), motion_.totalX(), motion_.totalY(), b, down));
    return true;
}

bool Controller::onWheel(int dx, int dy) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!active_) return false;
    if (dx == 0 && dy == 0) return true;
    auto clamp16 = [](int v) { return (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v); };
    out_.sendReliable(proto::wheel(clamp16(dx), clamp16(dy)));
    return true;
}

bool Controller::onKey(uint16_t hid, bool down) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!active_) return false;
    if (hid == 0) return true;  // no equivalent on Windows: swallow, send nothing
    if (options_.swapCmdCtrl) hid = keymap::swapCmdCtrl(hid);
    out_.sendReliable(proto::key(hid, down));
    return true;
}

void Controller::activate(double along) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (active_) return;
    active_ = true;
    // Sync the totals first so the server's starting point matches ours.
    out_.sendReliable(motion_.current());
    const uint16_t a =
        along < 0 ? proto::kNoPosition : (uint16_t)std::lround(std::fmin(along, 1.0) * 65534.0);
    out_.sendReliable(proto::enter(opposite(options_.windowsSide), a));
    std::cout << "[client] controlling Windows (Ctrl+Option+K to switch back)\n";
}

void Controller::deactivate() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!active_) return;
    active_ = false;
    syncPending_ = false;
    out_.sendReliable(proto::exitControl());
    std::cout << "[client] back on the Mac\n";
}

void Controller::onServerMessage(const proto::Message& m) {
    if (m.type != proto::Msg::Leave) return;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!active_) return;
        // The server has already released everything; no Exit needed.
        active_ = false;
        syncPending_ = false;
    }
    std::cout << "[client] back on the Mac (edge)\n";
    // Outside the lock: the callback moves the Mac cursor and may call back in.
    if (onReturnedToMac) onReturnedToMac(m.along / 65535.0);
}

void Controller::tick(Clock::time_point now) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (active_ && syncPending_ && now - lastMotion_ > std::chrono::milliseconds(30)) {
        out_.sendReliable(motion_.current());
        syncPending_ = false;
    }
}
