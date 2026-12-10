// inject_win.h - replays input on Windows with SendInput (Windows only).
#pragma once

#include "input/input_sink.h"

#include <chrono>
#include <set>

class WinInjector : public InputSink {
public:
    WinInjector();

    void moveBy(int dx, int dy) override;
    void moveToEdge(proto::Edge edge, double along) override;
    void cursorPosition(double& fx, double& fy) override;
    void button(proto::Button b, bool down) override;
    void wheel(int dx, int dy) override;
    void key(uint16_t hid, bool down) override;
    void releaseAll() override;

private:
    struct Desktop { long left, top, width, height; };
    static Desktop desktop();
    void moveTo(long x, long y);

    // Where we last put the cursor. We track it ourselves rather than read
    // GetCursorPos() before every move: SendInput is processed asynchronously, so
    // GetCursorPos can lag a move behind, and adding deltas to a stale position
    // would lose movement.
    long x_ = 0, y_ = 0;
    bool havePosition_ = false;
    std::chrono::steady_clock::time_point lastMove_{};

    std::set<uint16_t> keysDown_;  // HID usages we pressed and haven't released
    bool buttonsDown_[proto::kButtonCount] = {};
};
