// session.h - server-side meaning of the messages from one client.
//
// The QUIC server only moves bytes. This class decides what they do: apply motion
// with the running-total trick, ignore input while control is on the Mac, notice
// when the cursor is pushed back against the edge facing the Mac, and release
// everything when control leaves or the client disconnects.
#pragma once

#include "input/input_sink.h"
#include "protocol.h"

#include <functional>
#include <utility>

class InputSession {
public:
    // `reply(message, unreliable)` sends a message back to this client.
    using ReplyFn = std::function<void(const proto::Message&, bool unreliable)>;

    InputSession(InputSink& sink, ReplyFn reply) : sink_(sink), reply_(std::move(reply)) {}

    // Handles one message. `fromDatagram` says which channel it came on (a Ping is
    // answered on the same one). Returns false on a protocol error: close the connection.
    bool handle(const proto::Message& m, bool fromDatagram);

    // The connection is gone: release anything still held.
    void disconnected();

    bool active() const { return active_; }

private:
    void applyMotion(uint32_t seq, int32_t x, int32_t y);
    bool anyButtonDown() const;
    void deactivate();

    InputSink& sink_;
    ReplyFn reply_;
    proto::MotionTracker motion_;
    bool helloSeen_ = false;
    bool active_ = false;               // is the Mac currently controlling this PC?
    proto::Edge returnEdge_ = proto::Edge::None;
    bool buttonsDown_[proto::kButtonCount] = {};
};
