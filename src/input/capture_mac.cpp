// capture_mac.cpp - see capture_mac.h.
#include "input/capture_mac.h"

#include "input/keymap.h"

#include <ApplicationServices/ApplicationServices.h>

#include <atomic>
#include <chrono>
#include <cmath>
#include <future>
#include <iostream>
#include <mutex>
#include <thread>

using proto::Edge;

namespace {

// Device-dependent modifier bits in CGEventFlags (IOKit's NX_DEVICE*KEYMASK). They
// tell left and right modifiers apart, which the generic flags don't.
constexpr uint64_t kLeftCtrl = 0x00000001, kLeftShift = 0x00000002, kRightShift = 0x00000004;
constexpr uint64_t kLeftCmd = 0x00000008, kRightCmd = 0x00000010, kLeftAlt = 0x00000020;
constexpr uint64_t kRightAlt = 0x00000040, kRightCtrl = 0x00002000;

constexpr uint16_t kMacKeyK = 0x28;     // kVK_ANSI_K: the hotkey is Ctrl+Option+K
constexpr uint16_t kMacCapsLock = 0x39;

// Which device bit a modifier keycode corresponds to (0 = not a modifier with one).
uint64_t modifierBit(uint16_t macKey) {
    switch (macKey) {
    case 0x3B: return kLeftCtrl;
    case 0x3E: return kRightCtrl;
    case 0x38: return kLeftShift;
    case 0x3C: return kRightShift;
    case 0x3A: return kLeftAlt;
    case 0x3D: return kRightAlt;
    case 0x37: return kLeftCmd;
    case 0x36: return kRightCmd;
    default: return 0;
    }
}

struct Bounds { double minX, minY, maxX, maxY; };

// The bounding box of all displays, in global points (origin: top-left of the main display).
Bounds desktopBounds() {
    CGDirectDisplayID ids[16];
    uint32_t count = 0;
    Bounds b{0, 0, 0, 0};
    if (CGGetActiveDisplayList(16, ids, &count) != kCGErrorSuccess || count == 0) {
        CGRect r = CGDisplayBounds(CGMainDisplayID());
        return {r.origin.x, r.origin.y, r.origin.x + r.size.width, r.origin.y + r.size.height};
    }
    for (uint32_t i = 0; i < count; ++i) {
        CGRect r = CGDisplayBounds(ids[i]);
        if (i == 0) b = {r.origin.x, r.origin.y, r.origin.x + r.size.width, r.origin.y + r.size.height};
        b.minX = std::fmin(b.minX, r.origin.x);
        b.minY = std::fmin(b.minY, r.origin.y);
        b.maxX = std::fmax(b.maxX, r.origin.x + r.size.width);
        b.maxY = std::fmax(b.maxY, r.origin.y + r.size.height);
    }
    return b;
}

}  // namespace

struct MacCapture::Impl {
    explicit Impl(Controller& c) : controller(c) {}

    Controller& controller;
    CFMachPortRef tap = nullptr;
    CFRunLoopSourceRef source = nullptr;
    std::atomic<CFRunLoopRef> loop{nullptr};
    std::thread thread;

    std::mutex cursorMutex;
    bool frozen = false;            // cursor detached from the mouse and hidden
    bool hotkeyKeyDown = false;     // swallow the K key-up that follows the hotkey

    Bounds bounds{0, 0, 0, 0};
    std::chrono::steady_clock::time_point boundsTime{};

    static CGEventRef onEvent(CGEventTapProxy, CGEventType type, CGEventRef event, void* ctx) {
        return ((Impl*)ctx)->handle(type, event);
    }

    CGEventRef handle(CGEventType type, CGEventRef event);
    bool handleHotkey(CGEventType type, CGEventRef event);
    void checkEdge(CGEventRef event, double dx, double dy);
    void freeze();
    void unfreeze(bool warp, double x, double y);
    const Bounds& currentBounds();
};

const Bounds& MacCapture::Impl::currentBounds() {
    // Displays can be plugged in or rearranged; refresh once a second.
    auto now = std::chrono::steady_clock::now();
    if (now - boundsTime > std::chrono::seconds(1)) {
        bounds = desktopBounds();
        boundsTime = now;
    }
    return bounds;
}

void MacCapture::Impl::freeze() {
    std::lock_guard<std::mutex> lock(cursorMutex);
    if (frozen) return;
    frozen = true;
    // The mouse keeps producing movement events (with deltas), but the pointer stays put.
    CGAssociateMouseAndMouseCursorPosition(false);
    CGDisplayHideCursor(kCGDirectMainDisplay);
}

void MacCapture::Impl::unfreeze(bool warp, double x, double y) {
    std::lock_guard<std::mutex> lock(cursorMutex);
    if (warp) CGWarpMouseCursorPosition(CGPointMake(x, y));
    if (!frozen) return;
    frozen = false;
    CGAssociateMouseAndMouseCursorPosition(true);
    CGDisplayShowCursor(kCGDirectMainDisplay);
}

// Ctrl+Option+K toggles between controlling the Mac and Windows. It is checked
// first, so it works in both states and is never forwarded.
bool MacCapture::Impl::handleHotkey(CGEventType type, CGEventRef event) {
    if (type != kCGEventKeyDown && type != kCGEventKeyUp) return false;
    const auto keycode = (uint16_t)CGEventGetIntegerValueField(event, kCGKeyboardEventKeycode);
    if (keycode != kMacKeyK) return false;

    if (type == kCGEventKeyUp) {
        if (!hotkeyKeyDown) return false;
        hotkeyKeyDown = false;
        return true;  // swallow the release of the hotkey's K
    }
    const CGEventFlags flags = CGEventGetFlags(event);
    const bool chord = (flags & kCGEventFlagMaskControl) && (flags & kCGEventFlagMaskAlternate) &&
                       !(flags & kCGEventFlagMaskCommand);
    if (!chord) return false;

    hotkeyKeyDown = true;
    if (CGEventGetIntegerValueField(event, kCGKeyboardEventAutorepeat)) return true;  // held down
    if (controller.active()) {
        controller.deactivate();
        unfreeze(false, 0, 0);
    } else {
        freeze();
        controller.activate(-1);  // keep the Windows cursor where it is
    }
    return true;
}

// Moving the Mac pointer against the edge facing Windows switches control over.
void MacCapture::Impl::checkEdge(CGEventRef event, double dx, double dy) {
    const Edge side = controller.windowsSide();
    if (side == Edge::None) return;
    const CGPoint p = CGEventGetLocation(event);
    const Bounds& b = currentBounds();
    const double w = std::fmax(1.0, b.maxX - b.minX), h = std::fmax(1.0, b.maxY - b.minY);

    bool cross = false;
    double along = 0;
    switch (side) {
    case Edge::Right: cross = p.x >= b.maxX - 1 && dx > 0; along = (p.y - b.minY) / h; break;
    case Edge::Left: cross = p.x <= b.minX && dx < 0; along = (p.y - b.minY) / h; break;
    case Edge::Bottom: cross = p.y >= b.maxY - 1 && dy > 0; along = (p.x - b.minX) / w; break;
    case Edge::Top: cross = p.y <= b.minY && dy < 0; along = (p.x - b.minX) / w; break;
    case Edge::None: break;
    }
    if (!cross) return;
    freeze();
    controller.activate(std::fmin(1.0, std::fmax(0.0, along)));
}

CGEventRef MacCapture::Impl::handle(CGEventType type, CGEventRef event) {
    // macOS turns a tap off if a callback is too slow, or the user presses a secure
    // key combination. Turn it straight back on.
    if (type == kCGEventTapDisabledByTimeout || type == kCGEventTapDisabledByUserInput) {
        if (tap) CGEventTapEnable(tap, true);
        return event;
    }
    if (handleHotkey(type, event)) return nullptr;

    // Returning nullptr swallows the event; returning `event` lets the Mac have it.
    switch (type) {
    case kCGEventMouseMoved:
    case kCGEventLeftMouseDragged:
    case kCGEventRightMouseDragged:
    case kCGEventOtherMouseDragged: {
        // Deltas are reported even while the cursor is frozen at the screen edge.
        const double dx = CGEventGetDoubleValueField(event, kCGMouseEventDeltaX);
        const double dy = CGEventGetDoubleValueField(event, kCGMouseEventDeltaY);
        if (controller.onMotion(dx, dy)) return nullptr;
        // Only a plain move switches screens, not a drag (a button is held during a drag).
        if (type == kCGEventMouseMoved) checkEdge(event, dx, dy);
        return controller.active() ? nullptr : event;
    }

    case kCGEventLeftMouseDown:
    case kCGEventLeftMouseUp:
        return controller.onButton(proto::Button::Left, type == kCGEventLeftMouseDown) ? nullptr : event;
    case kCGEventRightMouseDown:
    case kCGEventRightMouseUp:
        return controller.onButton(proto::Button::Right, type == kCGEventRightMouseDown) ? nullptr : event;
    case kCGEventOtherMouseDown:
    case kCGEventOtherMouseUp: {
        const int64_t n = CGEventGetIntegerValueField(event, kCGMouseEventButtonNumber);
        proto::Button b = n == 3 ? proto::Button::Back : n == 4 ? proto::Button::Forward
                                                                : proto::Button::Middle;
        return controller.onButton(b, type == kCGEventOtherMouseDown) ? nullptr : event;
    }

    case kCGEventScrollWheel: {
        if (!controller.active()) return event;
        // Trackpads and Magic Mice report "continuous" pixel deltas; wheel mice
        // report lines. Windows wants 120 units per notch; 40 pixels ~ one notch.
        // The Mac has already applied the user's natural-scrolling setting.
        int dy, dx;
        if (CGEventGetIntegerValueField(event, kCGScrollWheelEventIsContinuous)) {
            dy = (int)CGEventGetIntegerValueField(event, kCGScrollWheelEventPointDeltaAxis1) * 3;
            dx = (int)CGEventGetIntegerValueField(event, kCGScrollWheelEventPointDeltaAxis2) * 3;
        } else {
            dy = (int)CGEventGetIntegerValueField(event, kCGScrollWheelEventDeltaAxis1) * 120;
            dx = (int)CGEventGetIntegerValueField(event, kCGScrollWheelEventDeltaAxis2) * 120;
        }
        // Mac horizontal: positive = left. Windows horizontal: positive = right.
        controller.onWheel(-dx, dy);
        return nullptr;
    }

    case kCGEventKeyDown:
    case kCGEventKeyUp: {
        const auto keycode = (uint16_t)CGEventGetIntegerValueField(event, kCGKeyboardEventKeycode);
        // Auto-repeat arrives as repeated key-downs; forwarding them repeats on Windows too.
        return controller.onKey(keymap::macToHid(keycode), type == kCGEventKeyDown) ? nullptr : event;
    }

    case kCGEventFlagsChanged: {
        // Modifier keys (Shift, Ctrl, Option, Cmd, Caps Lock) only produce this event.
        if (!controller.active()) return event;
        const auto keycode = (uint16_t)CGEventGetIntegerValueField(event, kCGKeyboardEventKeycode);
        const uint16_t hid = keymap::macToHid(keycode);
        if (keycode == kMacCapsLock) {
            // The Mac reports Caps Lock as a toggle, not as press and release:
            // tap it on Windows so the two lock states flip together.
            controller.onKey(hid, true);
            controller.onKey(hid, false);
        } else if (uint64_t bit = modifierBit(keycode)) {
            controller.onKey(hid, (CGEventGetFlags(event) & bit) != 0);
        }
        return nullptr;
    }

    default:
        return event;
    }
}

MacCapture::MacCapture(Controller& controller) : impl_(std::make_unique<Impl>(controller)) {}

MacCapture::~MacCapture() { stop(); }

bool MacCapture::start() {
    // Ask macOS whether we may watch input; with "prompt" it opens the settings dialog.
    const void* keys[] = {kAXTrustedCheckOptionPrompt};
    const void* values[] = {kCFBooleanTrue};
    CFDictionaryRef options =
        CFDictionaryCreate(kCFAllocatorDefault, keys, values, 1, &kCFTypeDictionaryKeyCallBacks,
                           &kCFTypeDictionaryValueCallBacks);
    const bool trusted = AXIsProcessTrustedWithOptions(options);
    CFRelease(options);
    if (!trusted) {
        std::cerr << "[capture] macOS has not given this terminal the Accessibility permission.\n"
                     "          Open System Settings > Privacy & Security > Accessibility,\n"
                     "          turn on your terminal app (Terminal, iTerm, VS Code...),\n"
                     "          then quit and reopen that app and run quickvm again.\n";
        return false;
    }

    // Warping the cursor normally freezes local input for 0.25 s; we don't want that.
    if (CGEventSourceRef src = CGEventSourceCreate(kCGEventSourceStateCombinedSessionState)) {
        CGEventSourceSetLocalEventsSuppressionInterval(src, 0.0);
        CFRelease(src);
    }

    std::promise<bool> started;
    auto startedFuture = started.get_future();
    Impl* impl = impl_.get();
    impl->thread = std::thread([impl, &started] {
        const CGEventMask mask =
            CGEventMaskBit(kCGEventMouseMoved) | CGEventMaskBit(kCGEventLeftMouseDragged) |
            CGEventMaskBit(kCGEventRightMouseDragged) | CGEventMaskBit(kCGEventOtherMouseDragged) |
            CGEventMaskBit(kCGEventLeftMouseDown) | CGEventMaskBit(kCGEventLeftMouseUp) |
            CGEventMaskBit(kCGEventRightMouseDown) | CGEventMaskBit(kCGEventRightMouseUp) |
            CGEventMaskBit(kCGEventOtherMouseDown) | CGEventMaskBit(kCGEventOtherMouseUp) |
            CGEventMaskBit(kCGEventScrollWheel) | CGEventMaskBit(kCGEventKeyDown) |
            CGEventMaskBit(kCGEventKeyUp) | CGEventMaskBit(kCGEventFlagsChanged);
        // The HID tap sees events first, before the window server acts on them
        // (so even Cmd+Tab can be forwarded). Fall back to the session tap.
        impl->tap = CGEventTapCreate(kCGHIDEventTap, kCGHeadInsertEventTap, kCGEventTapOptionDefault,
                                     mask, &Impl::onEvent, impl);
        if (!impl->tap)
            impl->tap = CGEventTapCreate(kCGSessionEventTap, kCGHeadInsertEventTap,
                                         kCGEventTapOptionDefault, mask, &Impl::onEvent, impl);
        if (!impl->tap) {
            started.set_value(false);
            return;
        }
        impl->source = CFMachPortCreateRunLoopSource(kCFAllocatorDefault, impl->tap, 0);
        CFRunLoopRef loop = CFRunLoopGetCurrent();
        CFRunLoopAddSource(loop, impl->source, kCFRunLoopCommonModes);
        CGEventTapEnable(impl->tap, true);
        impl->loop = loop;
        started.set_value(true);
        CFRunLoopRun();  // delivers tap events to onEvent until stop() stops the loop
    });

    if (!startedFuture.get()) {
        impl->thread.join();
        std::cerr << "[capture] could not create the event tap (permission missing?)\n";
        return false;
    }
    std::cout << "[capture] watching the keyboard and mouse. Ctrl+Option+K switches screens.\n";
    return true;
}

void MacCapture::stop() {
    if (!impl_) return;
    if (CFRunLoopRef loop = impl_->loop.exchange(nullptr)) CFRunLoopStop(loop);
    if (impl_->thread.joinable()) impl_->thread.join();
    if (impl_->tap) {
        CGEventTapEnable(impl_->tap, false);
        CFRelease(impl_->source);
        CFRelease(impl_->tap);
        impl_->tap = nullptr;
        impl_->source = nullptr;
    }
    impl_->unfreeze(false, 0, 0);  // never leave the user with a frozen, hidden cursor
}

void MacCapture::returnToMac(double along) {
    // Reappear just inside the Mac's edge that faces Windows, at the same height
    // (or position) where the Windows cursor left.
    const Bounds b = desktopBounds();
    const double x = b.minX + along * (b.maxX - b.minX - 1);
    const double y = b.minY + along * (b.maxY - b.minY - 1);
    switch (impl_->controller.windowsSide()) {
    case Edge::Right: impl_->unfreeze(true, b.maxX - 3, y); break;
    case Edge::Left: impl_->unfreeze(true, b.minX + 2, y); break;
    case Edge::Bottom: impl_->unfreeze(true, x, b.maxY - 3); break;
    case Edge::Top: impl_->unfreeze(true, x, b.minY + 2); break;
    case Edge::None: impl_->unfreeze(false, 0, 0); break;
    }
}

void MacCapture::releaseCursor() { impl_->unfreeze(false, 0, 0); }
