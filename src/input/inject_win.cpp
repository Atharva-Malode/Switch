// inject_win.cpp - see inject_win.h.
//
// SendInput feeds events into the same queue as real hardware, so every app sees
// them as ordinary mouse/keyboard input. Two limits come from Windows itself:
//  - UIPI: a normal process can't inject into an elevated (admin) window, such as
//    Task Manager. Run the server as administrator if you need that.
//  - The secure desktop (Ctrl+Alt+Del, UAC prompts, the lock screen) never accepts
//    injected input.
#include "input/inject_win.h"

#include "input/keymap.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <iostream>

WinInjector::WinInjector() {
    // Without this, on a scaled display (125%, 150%...) Windows would report
    // "logical" coordinates and the cursor math would be off. Per-monitor-aware
    // processes see real pixels on every monitor.
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
}

WinInjector::Desktop WinInjector::desktop() {
    // The "virtual screen" is the bounding box of all monitors.
    return {GetSystemMetrics(SM_XVIRTUALSCREEN), GetSystemMetrics(SM_YVIRTUALSCREEN),
            std::max(1, GetSystemMetrics(SM_CXVIRTUALSCREEN)),
            std::max(1, GetSystemMetrics(SM_CYVIRTUALSCREEN))};
}

static void send(INPUT& input) {
    static bool warned = false;
    if (SendInput(1, &input, sizeof(INPUT)) != 1 && !warned) {
        warned = true;
        std::cerr << "[inject] SendInput was blocked (error " << GetLastError()
                  << "). Is an admin window in front? Run the server as administrator.\n";
    }
}

void WinInjector::moveTo(long x, long y) {
    const Desktop d = desktop();
    x = std::clamp(x, d.left, d.left + d.width - 1);
    y = std::clamp(y, d.top, d.top + d.height - 1);
    x_ = x;
    y_ = y;
    havePosition_ = true;
    lastMove_ = std::chrono::steady_clock::now();

    // Absolute coordinates are "normalized": 0..65535 across the virtual desktop.
    // Windows maps them back with pixel = norm * size / 65536, so round up here to
    // land on exactly the pixel we want.
    INPUT in{};
    in.type = INPUT_MOUSE;
    in.mi.dx = (LONG)std::min<long long>(65535, ((long long)(x - d.left) * 65536 + d.width - 1) / d.width);
    in.mi.dy = (LONG)std::min<long long>(65535, ((long long)(y - d.top) * 65536 + d.height - 1) / d.height);
    // Absolute moves avoid Windows' own pointer acceleration being applied on top of
    // the Mac's: the Mac has already turned hand movement into pointer movement.
    in.mi.dwFlags = MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE | MOUSEEVENTF_VIRTUALDESK;
    send(in);
}

void WinInjector::moveBy(int dx, int dy) {
    // If we haven't moved for a while, someone may have used this PC's own mouse:
    // start again from where the cursor really is.
    const auto now = std::chrono::steady_clock::now();
    if (!havePosition_ || now - lastMove_ > std::chrono::milliseconds(300)) {
        POINT p{};
        GetCursorPos(&p);
        x_ = p.x;
        y_ = p.y;
    }
    moveTo(x_ + dx, y_ + dy);
}

void WinInjector::moveToEdge(proto::Edge edge, double along) {
    const Desktop d = desktop();
    const long right = d.left + d.width - 1, bottom = d.top + d.height - 1;
    const long ax = d.left + std::lround(along * (d.width - 1));
    const long ay = d.top + std::lround(along * (d.height - 1));
    // A couple of pixels inside the edge, so a tiny wobble doesn't bounce control back.
    switch (edge) {
    case proto::Edge::Left: moveTo(d.left + 2, ay); break;
    case proto::Edge::Right: moveTo(right - 2, ay); break;
    case proto::Edge::Top: moveTo(ax, d.top + 2); break;
    case proto::Edge::Bottom: moveTo(ax, bottom - 2); break;
    case proto::Edge::None: break;
    }
}

void WinInjector::cursorPosition(double& fx, double& fy) {
    if (!havePosition_) {
        POINT p{};
        GetCursorPos(&p);
        x_ = p.x;
        y_ = p.y;
    }
    const Desktop d = desktop();
    fx = d.width > 1 ? double(x_ - d.left) / (d.width - 1) : 0;
    fy = d.height > 1 ? double(y_ - d.top) / (d.height - 1) : 0;
}

void WinInjector::button(proto::Button b, bool down) {
    INPUT in{};
    in.type = INPUT_MOUSE;
    switch (b) {
    case proto::Button::Left: in.mi.dwFlags = down ? MOUSEEVENTF_LEFTDOWN : MOUSEEVENTF_LEFTUP; break;
    case proto::Button::Right: in.mi.dwFlags = down ? MOUSEEVENTF_RIGHTDOWN : MOUSEEVENTF_RIGHTUP; break;
    case proto::Button::Middle: in.mi.dwFlags = down ? MOUSEEVENTF_MIDDLEDOWN : MOUSEEVENTF_MIDDLEUP; break;
    case proto::Button::Back:
    case proto::Button::Forward:
        in.mi.dwFlags = down ? MOUSEEVENTF_XDOWN : MOUSEEVENTF_XUP;
        in.mi.mouseData = b == proto::Button::Back ? XBUTTON1 : XBUTTON2;
        break;
    }
    buttonsDown_[(int)b] = down;
    send(in);
}

void WinInjector::wheel(int dx, int dy) {
    INPUT in{};
    in.type = INPUT_MOUSE;
    if (dy != 0) {
        in.mi.dwFlags = MOUSEEVENTF_WHEEL;
        in.mi.mouseData = (DWORD)dy;  // signed value stored in a DWORD, as Windows expects
        send(in);
    }
    if (dx != 0) {
        in.mi.dwFlags = MOUSEEVENTF_HWHEEL;
        in.mi.mouseData = (DWORD)dx;
        send(in);
    }
}

void WinInjector::key(uint16_t hid, bool down) {
    const keymap::WinKey k = keymap::hidToWindows(hid);
    if (k.scan == 0 && k.vk == 0) return;  // no Windows equivalent

    INPUT in{};
    in.type = INPUT_KEYBOARD;
    if (k.vk) {
        // Keys whose scancodes are special-cased by Windows (Pause, Print Screen,
        // media keys) are more reliable as virtual keys.
        in.ki.wVk = k.vk;
        in.ki.wScan = k.scan;
    } else {
        // Scancodes describe the physical key, so the Windows keyboard layout decides
        // which character it types, exactly like a real keyboard plugged into this PC.
        in.ki.wScan = k.scan;
        in.ki.dwFlags = KEYEVENTF_SCANCODE;
    }
    if (k.extended) in.ki.dwFlags |= KEYEVENTF_EXTENDEDKEY;
    if (!down) in.ki.dwFlags |= KEYEVENTF_KEYUP;

    if (down) keysDown_.insert(hid);
    else keysDown_.erase(hid);
    send(in);
}

void WinInjector::releaseAll() {
    // Copy first: key() erases from the set we'd be iterating.
    const std::set<uint16_t> held = keysDown_;
    for (uint16_t hid : held) key(hid, false);
    for (int b = 0; b < proto::kButtonCount; ++b)
        if (buttonsDown_[b]) button((proto::Button)b, false);
}
