// keymap.h - key code translation.
//
// On the wire every key is a USB HID "usage" code (keyboard page 0x07). That is the
// code a USB keyboard itself sends, so it is neutral between platforms:
//
//   Mac virtual keycode (kVK_*)  --macToHid-->  HID usage  --hidToWindows-->  Windows scancode
//
// Both tables are plain data, so they compile and are tested on every platform.
#pragma once

#include <cstdint>

namespace keymap {

// HID usages used by name elsewhere.
constexpr uint16_t kHidK = 0x0E;
constexpr uint16_t kHidLeftCtrl = 0xE0;
constexpr uint16_t kHidLeftShift = 0xE1;
constexpr uint16_t kHidLeftAlt = 0xE2;
constexpr uint16_t kHidLeftGui = 0xE3;   // Cmd on Mac, Windows key on Windows
constexpr uint16_t kHidRightCtrl = 0xE4;
constexpr uint16_t kHidRightShift = 0xE5;
constexpr uint16_t kHidRightAlt = 0xE6;
constexpr uint16_t kHidRightGui = 0xE7;
constexpr uint16_t kHidCapsLock = 0x39;

// Mac virtual keycode -> HID usage. Returns 0 for keys with no equivalent (e.g. fn).
uint16_t macToHid(uint16_t macKeycode);

// How Windows should inject a HID usage.
struct WinKey {
    uint16_t scan = 0;      // Set-1 scancode (0 = no mapping)
    bool extended = false;  // needs the E0 prefix (KEYEVENTF_EXTENDEDKEY)
    uint8_t vk = 0;         // if non-zero, inject this virtual key instead of the scancode
};
WinKey hidToWindows(uint16_t hid);

// With --swap-cmd-ctrl, Cmd+C on the Mac becomes Ctrl+C on Windows (and Ctrl becomes Win).
uint16_t swapCmdCtrl(uint16_t hid);

}  // namespace keymap
