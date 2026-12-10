// keymap.cpp - see keymap.h. Sources: Apple's HIToolbox/Events.h (kVK_* codes),
// the USB HID Usage Tables (keyboard page 0x07), and Microsoft's "Keyboard scan
// code specification" (HID usage -> scan code set 1).
#include "keymap.h"

namespace keymap {

uint16_t macToHid(uint16_t k) {
    switch (k) {
    // Letters
    case 0x00: return 0x04;  // A
    case 0x0B: return 0x05;  // B
    case 0x08: return 0x06;  // C
    case 0x02: return 0x07;  // D
    case 0x0E: return 0x08;  // E
    case 0x03: return 0x09;  // F
    case 0x05: return 0x0A;  // G
    case 0x04: return 0x0B;  // H
    case 0x22: return 0x0C;  // I
    case 0x26: return 0x0D;  // J
    case 0x28: return 0x0E;  // K
    case 0x25: return 0x0F;  // L
    case 0x2E: return 0x10;  // M
    case 0x2D: return 0x11;  // N
    case 0x1F: return 0x12;  // O
    case 0x23: return 0x13;  // P
    case 0x0C: return 0x14;  // Q
    case 0x0F: return 0x15;  // R
    case 0x01: return 0x16;  // S
    case 0x11: return 0x17;  // T
    case 0x20: return 0x18;  // U
    case 0x09: return 0x19;  // V
    case 0x0D: return 0x1A;  // W
    case 0x07: return 0x1B;  // X
    case 0x10: return 0x1C;  // Y
    case 0x06: return 0x1D;  // Z
    // Number row
    case 0x12: return 0x1E;  // 1
    case 0x13: return 0x1F;  // 2
    case 0x14: return 0x20;  // 3
    case 0x15: return 0x21;  // 4
    case 0x17: return 0x22;  // 5
    case 0x16: return 0x23;  // 6
    case 0x1A: return 0x24;  // 7
    case 0x1C: return 0x25;  // 8
    case 0x19: return 0x26;  // 9
    case 0x1D: return 0x27;  // 0
    // Main block
    case 0x24: return 0x28;  // Return
    case 0x35: return 0x29;  // Escape
    case 0x33: return 0x2A;  // Delete (backspace)
    case 0x30: return 0x2B;  // Tab
    case 0x31: return 0x2C;  // Space
    case 0x1B: return 0x2D;  // -
    case 0x18: return 0x2E;  // =
    case 0x21: return 0x2F;  // [
    case 0x1E: return 0x30;  // ]
    case 0x2A: return 0x31;  // backslash
    case 0x29: return 0x33;  // ;
    case 0x27: return 0x34;  // '
    case 0x32: return 0x35;  // `
    case 0x2B: return 0x36;  // ,
    case 0x2F: return 0x37;  // .
    case 0x2C: return 0x38;  // /
    case 0x0A: return 0x64;  // ISO section key (next to left shift on ISO boards)
    case 0x39: return kHidCapsLock;
    // Function keys
    case 0x7A: return 0x3A;  // F1
    case 0x78: return 0x3B;  // F2
    case 0x63: return 0x3C;  // F3
    case 0x76: return 0x3D;  // F4
    case 0x60: return 0x3E;  // F5
    case 0x61: return 0x3F;  // F6
    case 0x62: return 0x40;  // F7
    case 0x64: return 0x41;  // F8
    case 0x65: return 0x42;  // F9
    case 0x6D: return 0x43;  // F10
    case 0x67: return 0x44;  // F11
    case 0x6F: return 0x45;  // F12
    case 0x69: return 0x68;  // F13
    case 0x6B: return 0x69;  // F14
    case 0x71: return 0x6A;  // F15
    case 0x6A: return 0x6B;  // F16
    case 0x40: return 0x6C;  // F17
    case 0x4F: return 0x6D;  // F18
    case 0x50: return 0x6E;  // F19
    case 0x5A: return 0x6F;  // F20
    // Navigation
    case 0x72: return 0x49;  // Help -> Insert (same position on full-size boards)
    case 0x73: return 0x4A;  // Home
    case 0x74: return 0x4B;  // Page Up
    case 0x75: return 0x4C;  // Forward Delete
    case 0x77: return 0x4D;  // End
    case 0x79: return 0x4E;  // Page Down
    case 0x7C: return 0x4F;  // Right
    case 0x7B: return 0x50;  // Left
    case 0x7D: return 0x51;  // Down
    case 0x7E: return 0x52;  // Up
    // Keypad
    case 0x47: return 0x53;  // Clear -> Num Lock (same position)
    case 0x4B: return 0x54;  // /
    case 0x43: return 0x55;  // *
    case 0x4E: return 0x56;  // -
    case 0x45: return 0x57;  // +
    case 0x4C: return 0x58;  // Enter
    case 0x53: return 0x59;  // 1
    case 0x54: return 0x5A;  // 2
    case 0x55: return 0x5B;  // 3
    case 0x56: return 0x5C;  // 4
    case 0x57: return 0x5D;  // 5
    case 0x58: return 0x5E;  // 6
    case 0x59: return 0x5F;  // 7
    case 0x5B: return 0x60;  // 8
    case 0x5C: return 0x61;  // 9
    case 0x52: return 0x62;  // 0
    case 0x41: return 0x63;  // .
    case 0x51: return 0x67;  // =
    // Media keys (only on some keyboards; the top-row media keys are different events)
    case 0x4A: return 0x7F;  // Mute
    case 0x48: return 0x80;  // Volume Up
    case 0x49: return 0x81;  // Volume Down
    // Japanese (JIS) keys
    case 0x5E: return 0x87;  // _ (International1, "Ro")
    case 0x5D: return 0x89;  // Yen (International3)
    case 0x5F: return 0x85;  // keypad comma
    case 0x68: return 0x90;  // Kana (LANG1)
    case 0x66: return 0x91;  // Eisu (LANG2)
    // Modifiers
    case 0x3B: return kHidLeftCtrl;
    case 0x38: return kHidLeftShift;
    case 0x3A: return kHidLeftAlt;    // Option
    case 0x37: return kHidLeftGui;    // Command
    case 0x3E: return kHidRightCtrl;
    case 0x3C: return kHidRightShift;
    case 0x3D: return kHidRightAlt;
    case 0x36: return kHidRightGui;
    default: return 0;                // includes fn (0x3F): Windows has no such key
    }
}

WinKey hidToWindows(uint16_t hid) {
    // Letters and digits follow the physical layout of scan code set 1.
    static const uint8_t letters[26] = {
        0x1E, 0x30, 0x2E, 0x20, 0x12, 0x21, 0x22, 0x23, 0x17, 0x24, 0x25, 0x26, 0x32,  // a-m
        0x31, 0x18, 0x19, 0x10, 0x13, 0x1F, 0x14, 0x16, 0x2F, 0x11, 0x2D, 0x15, 0x2C}; // n-z
    if (hid >= 0x04 && hid <= 0x1D) return {letters[hid - 0x04], false, 0};
    if (hid >= 0x1E && hid <= 0x27) return {(uint16_t)(0x02 + (hid - 0x1E)), false, 0};  // 1..0
    if (hid >= 0x3A && hid <= 0x43) return {(uint16_t)(0x3B + (hid - 0x3A)), false, 0};  // F1..F10
    if (hid >= 0x68 && hid <= 0x6F) return {(uint16_t)(0x64 + (hid - 0x68)), false, 0};  // F13..F20

    // Virtual-key codes used where a scancode is unreliable.
    constexpr uint8_t VK_SNAPSHOT_ = 0x2C, VK_PAUSE_ = 0x13;
    constexpr uint8_t VK_VOLUME_MUTE_ = 0xAD, VK_VOLUME_DOWN_ = 0xAE, VK_VOLUME_UP_ = 0xAF;

    switch (hid) {
    case 0x28: return {0x1C, false, 0};  // Enter
    case 0x29: return {0x01, false, 0};  // Escape
    case 0x2A: return {0x0E, false, 0};  // Backspace
    case 0x2B: return {0x0F, false, 0};  // Tab
    case 0x2C: return {0x39, false, 0};  // Space
    case 0x2D: return {0x0C, false, 0};  // -
    case 0x2E: return {0x0D, false, 0};  // =
    case 0x2F: return {0x1A, false, 0};  // [
    case 0x30: return {0x1B, false, 0};  // ]
    case 0x31: return {0x2B, false, 0};  // backslash
    case 0x32: return {0x2B, false, 0};  // non-US #
    case 0x33: return {0x27, false, 0};  // ;
    case 0x34: return {0x28, false, 0};  // '
    case 0x35: return {0x29, false, 0};  // `
    case 0x36: return {0x33, false, 0};  // ,
    case 0x37: return {0x34, false, 0};  // .
    case 0x38: return {0x35, false, 0};  // /
    case 0x39: return {0x3A, false, 0};  // Caps Lock
    case 0x44: return {0x57, false, 0};  // F11
    case 0x45: return {0x58, false, 0};  // F12
    case 0x46: return {0x37, true, VK_SNAPSHOT_};  // Print Screen
    case 0x47: return {0x46, false, 0};  // Scroll Lock
    case 0x48: return {0x45, false, VK_PAUSE_};    // Pause
    case 0x49: return {0x52, true, 0};   // Insert
    case 0x4A: return {0x47, true, 0};   // Home
    case 0x4B: return {0x49, true, 0};   // Page Up
    case 0x4C: return {0x53, true, 0};   // Delete
    case 0x4D: return {0x4F, true, 0};   // End
    case 0x4E: return {0x51, true, 0};   // Page Down
    case 0x4F: return {0x4D, true, 0};   // Right
    case 0x50: return {0x4B, true, 0};   // Left
    case 0x51: return {0x50, true, 0};   // Down
    case 0x52: return {0x48, true, 0};   // Up
    case 0x53: return {0x45, true, 0};   // Num Lock (extended, unlike Pause)
    case 0x54: return {0x35, true, 0};   // keypad /
    case 0x55: return {0x37, false, 0};  // keypad *
    case 0x56: return {0x4A, false, 0};  // keypad -
    case 0x57: return {0x4E, false, 0};  // keypad +
    case 0x58: return {0x1C, true, 0};   // keypad Enter
    case 0x59: return {0x4F, false, 0};  // keypad 1
    case 0x5A: return {0x50, false, 0};  // keypad 2
    case 0x5B: return {0x51, false, 0};  // keypad 3
    case 0x5C: return {0x4B, false, 0};  // keypad 4
    case 0x5D: return {0x4C, false, 0};  // keypad 5
    case 0x5E: return {0x4D, false, 0};  // keypad 6
    case 0x5F: return {0x47, false, 0};  // keypad 7
    case 0x60: return {0x48, false, 0};  // keypad 8
    case 0x61: return {0x49, false, 0};  // keypad 9
    case 0x62: return {0x52, false, 0};  // keypad 0
    case 0x63: return {0x53, false, 0};  // keypad .
    case 0x64: return {0x56, false, 0};  // ISO key next to left shift
    case 0x65: return {0x5D, true, 0};   // Application (context menu)
    case 0x67: return {0x59, false, 0};  // keypad =
    case 0x7F: return {0x20, true, VK_VOLUME_MUTE_};
    case 0x80: return {0x30, true, VK_VOLUME_UP_};
    case 0x81: return {0x2E, true, VK_VOLUME_DOWN_};
    case 0x85: return {0x7E, false, 0};  // keypad comma
    case 0x87: return {0x73, false, 0};  // International1 (Ro)
    case 0x89: return {0x7D, false, 0};  // International3 (Yen)
    case 0x90: return {0x72, false, 0};  // LANG1
    case 0x91: return {0x71, false, 0};  // LANG2
    case kHidLeftCtrl: return {0x1D, false, 0};
    case kHidLeftShift: return {0x2A, false, 0};
    case kHidLeftAlt: return {0x38, false, 0};
    case kHidLeftGui: return {0x5B, true, 0};
    case kHidRightCtrl: return {0x1D, true, 0};
    case kHidRightShift: return {0x36, false, 0};
    case kHidRightAlt: return {0x38, true, 0};
    case kHidRightGui: return {0x5C, true, 0};
    default: return {};
    }
}

uint16_t swapCmdCtrl(uint16_t hid) {
    switch (hid) {
    case kHidLeftCtrl: return kHidLeftGui;
    case kHidLeftGui: return kHidLeftCtrl;
    case kHidRightCtrl: return kHidRightGui;
    case kHidRightGui: return kHidRightCtrl;
    default: return hid;
    }
}

}  // namespace keymap
