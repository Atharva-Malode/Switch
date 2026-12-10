// capture_mac.h - captures the Mac's mouse and keyboard with a CGEventTap (macOS only).
//
// An event tap sees every input event before applications do. While control is on
// Windows, the tap forwards events to the Controller and swallows them (returns
// NULL), so they don't also act on the Mac. The Mac cursor is frozen in place with
// CGAssociateMouseAndMouseCursorPosition(false); the mouse still reports movement.
//
// Needs the Accessibility permission (System Settings > Privacy & Security >
// Accessibility) for the app that runs quickvm, e.g. Terminal or iTerm.
#pragma once

#include "controller.h"

#include <memory>

class MacCapture {
public:
    explicit MacCapture(Controller& controller);
    ~MacCapture();
    MacCapture(const MacCapture&) = delete;
    MacCapture& operator=(const MacCapture&) = delete;

    // Starts the tap on its own thread. False if permission is missing.
    bool start();
    void stop();

    // Control came back from Windows: unfreeze the Mac cursor and put it just
    // inside the edge facing Windows, at `along` (0..1) along that edge.
    void returnToMac(double along);

    // Control is going back to the Mac for another reason (hotkey, disconnect):
    // unfreeze the cursor where it is.
    void releaseCursor();

    struct Impl;  // Apple types stay out of this header

private:
    std::unique_ptr<Impl> impl_;
};
