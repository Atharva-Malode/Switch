// input_sink.h - where the server sends decoded input.
//
// On Windows this is the real injector (SendInput). In tests and the selftest it is
// a recording fake, and on a non-Windows server it just logs. Keeping the session
// logic behind this interface is what makes it testable without moving a real mouse.
#pragma once

#include "protocol.h"

#include <cstdint>

class InputSink {
public:
    virtual ~InputSink() = default;

    // Relative cursor movement in pixels.
    virtual void moveBy(int dx, int dy) = 0;

    // Puts the cursor just inside `edge`, at `along` (0..1) along that edge.
    virtual void moveToEdge(proto::Edge edge, double along) = 0;

    // Cursor position as fractions of the desktop: 0 = left/top, 1 = right/bottom.
    virtual void cursorPosition(double& fx, double& fy) = 0;

    virtual void button(proto::Button b, bool down) = 0;

    // Windows wheel units: 120 = one notch. Positive dy = scroll up, dx = right.
    virtual void wheel(int dx, int dy) = 0;

    // USB HID keyboard usage code (page 7).
    virtual void key(uint16_t hid, bool down) = 0;

    // Lets go of every key and button still held. Called when control leaves or the
    // connection drops, so nothing stays "stuck down".
    virtual void releaseAll() = 0;
};
