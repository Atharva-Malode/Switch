// controller.h - client-side logic, independent of how input is captured.
//
// The Mac capture code (or the `demo` mode, or a test) calls the on*() methods.
// The controller decides whether input is forwarded right now, keeps the motion
// running totals, and turns everything into protocol messages.
//
// Threads: on*() run on the capture thread, onServerMessage() on a MsQuic worker
// thread and tick() on the main thread, so all state is behind one mutex.
#pragma once

#include "protocol.h"

#include <chrono>
#include <functional>
#include <mutex>

// Where the controller's messages go (QuicClient in the real program).
class MessageSender {
public:
    virtual ~MessageSender() = default;
    virtual bool sendReliable(const proto::Message& m) = 0;
    virtual bool sendUnreliable(const proto::Message& m) = 0;
};

struct ControllerOptions {
    double speed = 1.0;                        // pointer speed multiplier
    proto::Edge windowsSide = proto::Edge::Right;  // where the PC sits next to the Mac
    bool swapCmdCtrl = false;
};

class Controller {
public:
    using Clock = std::chrono::steady_clock;

    Controller(MessageSender& out, const ControllerOptions& options);

    // Called when the server hands control back (edge return). The argument is the
    // position along the Mac's edge (0..1) where the Mac cursor should reappear.
    std::function<void(double along)> onReturnedToMac;

    // Capture-side events. They return true when the event was forwarded, which the
    // Mac capture uses to swallow it (so it doesn't also act on the Mac).
    bool onMotion(double dx, double dy);
    bool onButton(proto::Button b, bool down);
    bool onWheel(int dx, int dy);
    bool onKey(uint16_t hid, bool down);

    // Start / stop forwarding. `along` (0..1) is where the Mac cursor crossed its
    // edge, or negative when switching with the hotkey (keep the Windows cursor put).
    void activate(double along);
    void deactivate();
    void toggle() { active() ? deactivate() : activate(-1); }
    bool active() const;

    // Messages from the server (Leave, Pong).
    void onServerMessage(const proto::Message& m);

    // Call regularly (every few ms) from the main thread: sends the reliable motion
    // "sync" once the mouse has stopped, so a lost last datagram can't leave the
    // Windows cursor a few pixels short.
    void tick(Clock::time_point now);

    proto::Edge windowsSide() const { return options_.windowsSide; }

private:
    MessageSender& out_;
    ControllerOptions options_;
    mutable std::mutex mutex_;
    bool active_ = false;
    proto::MotionSender motion_;
    Clock::time_point lastMotion_{};
    bool syncPending_ = false;
};

// The Windows edge that faces the Mac is the opposite of where Windows sits.
proto::Edge opposite(proto::Edge e);
