// test_main.cpp - unit tests for the platform-neutral parts (doctest).
// Run with:  ctest --test-dir build   or   build/quickvm_tests
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest/doctest.h>

#include "controller.h"
#include "input/fake_sinks.h"
#include "input/keymap.h"
#include "protocol.h"
#include "session.h"
#include "sha256.h"

#include <cstring>
#include <string>
#include <vector>

using namespace proto;

// ---- protocol ------------------------------------------------------------------

TEST_CASE("every message type survives encode + decode") {
    const std::vector<Message> all = {
        hello(), motion(7, -123456, 98765), button(9, 1, -1, Button::Forward, true),
        wheel(-240, 120), key(0xE3, true), enter(Edge::Left, 1234), exitControl(),
        leave(65535), ping(0xDEADBEEF, 0x0123456789ABCDEFull), pong(1, 2)};
    for (const Message& m : all) {
        const std::vector<uint8_t> bytes = encode(m);
        Message d;
        REQUIRE(decodeFrame(bytes.data(), bytes.size(), d) == DecodeResult::Ok);
        CHECK(d.type == m.type);
        CHECK(d.version == m.version);
        CHECK(d.seq == m.seq);
        CHECK(d.totalX == m.totalX);
        CHECK(d.totalY == m.totalY);
        CHECK(d.button == m.button);
        CHECK(d.down == m.down);
        CHECK(d.wheelX == m.wheelX);
        CHECK(d.wheelY == m.wheelY);
        CHECK(d.hid == m.hid);
        CHECK(d.edge == m.edge);
        CHECK(d.along == m.along);
        CHECK(d.pingId == m.pingId);
        CHECK(d.timestamp == m.timestamp);
    }
}

TEST_CASE("frames are little-endian with a type and length header") {
    const std::vector<uint8_t> bytes = encode(key(0x1234, true));
    REQUIRE(bytes.size() == 5);
    CHECK(bytes[0] == (uint8_t)Msg::Key);
    CHECK(bytes[1] == 3);
    CHECK(bytes[2] == 0x34);
    CHECK(bytes[3] == 0x12);
    CHECK(bytes[4] == 1);
}

TEST_CASE("malformed and unknown frames") {
    Message m;
    const uint8_t tooShort[] = {(uint8_t)Msg::Key};
    CHECK(decodeFrame(tooShort, 1, m) == DecodeResult::Malformed);
    const uint8_t wrongSize[] = {(uint8_t)Msg::Key, 2, 0, 0};
    CHECK(decodeFrame(wrongSize, sizeof(wrongSize), m) == DecodeResult::Malformed);
    const uint8_t unknown[] = {200, 3, 1, 2, 3};
    CHECK(decodeFrame(unknown, sizeof(unknown), m) == DecodeResult::Unknown);
    const uint8_t badButton[] = {(uint8_t)Msg::Button, 14, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 9, 1};
    CHECK(decodeFrame(badButton, sizeof(badButton), m) == DecodeResult::Malformed);
}

TEST_CASE("stream decoder reassembles frames split at every byte") {
    std::vector<uint8_t> bytes;
    encode(hello(), bytes);
    encode(key(4, true), bytes);
    const uint8_t unknown[] = {201, 2, 9, 9};  // must be skipped
    bytes.insert(bytes.end(), unknown, unknown + sizeof(unknown));
    encode(motion(1, 2, 3), bytes);

    StreamDecoder dec;
    std::vector<Message> out;
    for (uint8_t b : bytes) {  // worst case: one byte per RECEIVE
        dec.feed(&b, 1);
        Message m;
        while (dec.next(m)) out.push_back(m);
    }
    REQUIRE(out.size() == 3);
    CHECK(out[0].type == Msg::Hello);
    CHECK(out[1].type == Msg::Key);
    CHECK(out[2].type == Msg::Motion);
    CHECK(out[2].totalY == 3);
    CHECK_FALSE(dec.failed());
}

TEST_CASE("stream decoder stops on a malformed frame") {
    StreamDecoder dec;
    const uint8_t bad[] = {(uint8_t)Msg::Key, 1, 0};
    dec.feed(bad, sizeof(bad));
    Message m;
    CHECK_FALSE(dec.next(m));
    CHECK(dec.failed());
}

// ---- motion running totals --------------------------------------------------------

TEST_CASE("motion tracker: lost datagrams lose no movement") {
    MotionSender sender;
    MotionTracker tracker;
    long long x = 0, y = 0;
    for (int i = 0; i < 100; ++i) {
        Message m = sender.add(2, -1);
        if (i % 3 == 0) continue;  // a third of the datagrams are lost
        int32_t dx, dy;
        if (tracker.update(m.seq, m.totalX, m.totalY, dx, dy)) {
            x += dx;
            y += dy;
        }
    }
    // The final reliable sync catches up whatever the last lost datagram carried.
    Message sync = sender.current();
    int32_t dx = 0, dy = 0;
    tracker.update(sync.seq, sync.totalX, sync.totalY, dx, dy);
    x += dx;
    y += dy;
    CHECK(x == 200);
    CHECK(y == -100);
}

TEST_CASE("motion tracker: late and duplicate samples are ignored") {
    MotionTracker t;
    int32_t dx, dy;
    CHECK(t.update(1, 10, 0, dx, dy));
    CHECK(dx == 10);
    CHECK(t.update(3, 30, 0, dx, dy));
    CHECK(dx == 20);
    CHECK_FALSE(t.update(2, 20, 0, dx, dy));  // arrived late: already counted in seq 3
    CHECK_FALSE(t.update(3, 30, 0, dx, dy));  // duplicate (e.g. the reliable sync)
}

TEST_CASE("motion tracker: sequence numbers and totals wrap around") {
    MotionTracker t;
    int32_t dx, dy;
    // Jump close to the wrap point first.
    REQUIRE(t.update(0x7FFFFFFF, 2147483600, 0, dx, dy));
    REQUIRE(t.update(0xFFFFFFF0u, 2147483640, 0, dx, dy));
    CHECK(dx == 40);
    // seq wraps from 0xFFFFFFF0 to 5, totalX overflows past INT32_MAX.
    REQUIRE(t.update(5, (int32_t)0x80000010u, 0, dx, dy));
    CHECK(dx == 2147483647 - 2147483640 + 1 + 0x10);  // = 24
}

TEST_CASE("motion sender keeps sub-pixel remainders") {
    MotionSender s(0.5);
    for (int i = 0; i < 10; ++i) s.add(1, 0);  // 10 x 0.5 = 5
    CHECK(s.totalX() == 5);
    CHECK(s.seq() == 10);
}

// ---- session (server logic) ----------------------------------------------------------

struct SessionFixture {
    RecordingSink sink;
    std::vector<std::pair<Message, bool>> replies;
    InputSession session{sink, [this](const Message& m, bool u) { replies.push_back({m, u}); }};
    uint32_t seq = 0;
    int32_t tx = 0, ty = 0;

    void move(int dx, int dy) {
        tx += dx;
        ty += dy;
        session.handle(motion(++seq, tx, ty), true);
    }
};

TEST_CASE("session: wrong protocol version is a protocol error") {
    SessionFixture f;
    Message h = hello();
    h.version = kVersion + 1;
    CHECK_FALSE(f.session.handle(h, false));
}

TEST_CASE("session: input only counts between Enter and Exit") {
    SessionFixture f;
    f.session.handle(hello(), false);
    f.move(50, 0);
    f.session.handle(key(4, true), false);
    CHECK(f.sink.movedX == 0);
    CHECK(f.sink.snapshot().empty());

    f.session.handle(enter(Edge::Left, kNoPosition), false);
    f.move(10, 5);
    CHECK(f.sink.movedX == 10);  // not 60: movement while inactive is skipped
    CHECK(f.sink.movedY == 5);
    f.session.handle(key(4, true), false);
    f.session.handle(exitControl(), false);
    f.session.handle(key(5, true), false);  // after Exit: ignored
    const auto ev = f.sink.snapshot();
    REQUIRE(ev.size() == 2);
    CHECK(ev[0] == "key 4 down");
    CHECK(ev[1] == "releaseAll");
}

TEST_CASE("session: a click carries the motion totals") {
    SessionFixture f;
    f.session.handle(hello(), false);
    f.session.handle(enter(Edge::None, kNoPosition), false);
    // The motion datagrams were lost; the click still moves the cursor first.
    f.session.handle(button(4, 40, -8, Button::Left, true), false);
    CHECK(f.sink.movedX == 40);
    CHECK(f.sink.movedY == -8);
    CHECK(f.sink.snapshot().back() == "button 0 down");
}

TEST_CASE("session: pushing against the Mac's edge sends Leave") {
    SessionFixture f;
    f.session.handle(hello(), false);
    f.session.handle(enter(Edge::Left, 32768), false);  // Mac is to the left
    CHECK(f.sink.x == 0);
    f.move(100, 0);
    CHECK(f.replies.empty());
    f.move(-500, 0);  // pinned at x = 0 and still pushing left
    REQUIRE(f.replies.size() == 1);
    CHECK(f.replies[0].first.type == Msg::Leave);
    CHECK_FALSE(f.replies[0].second);  // reliable
    CHECK(f.replies[0].first.along > 32000);
    CHECK(f.replies[0].first.along < 33500);
    CHECK_FALSE(f.session.active());
    CHECK(f.sink.snapshot().back() == "releaseAll");
}

TEST_CASE("session: no edge switch while dragging") {
    SessionFixture f;
    f.session.handle(hello(), false);
    f.session.handle(enter(Edge::Left, 0), false);
    f.session.handle(button(f.seq, f.tx, f.ty, Button::Left, true), false);
    f.move(-500, 0);
    CHECK(f.replies.empty());
    CHECK(f.session.active());
}

TEST_CASE("session: ping is answered on the same channel") {
    SessionFixture f;
    f.session.handle(hello(), false);
    f.session.handle(ping(5, 99), true);
    REQUIRE(f.replies.size() == 1);
    CHECK(f.replies[0].first.type == Msg::Pong);
    CHECK(f.replies[0].first.pingId == 5);
    CHECK(f.replies[0].first.timestamp == 99);
    CHECK(f.replies[0].second);
}

TEST_CASE("session: disconnect releases everything") {
    SessionFixture f;
    f.session.handle(hello(), false);
    f.session.handle(enter(Edge::None, kNoPosition), false);
    f.session.handle(key(0xE1, true), false);
    f.session.disconnected();
    CHECK(f.sink.snapshot().back() == "releaseAll");
}

// ---- controller (client logic) -------------------------------------------------------

struct FakeSender : MessageSender {
    std::vector<Message> reliable, unreliable;
    bool sendReliable(const Message& m) override { reliable.push_back(m); return true; }
    bool sendUnreliable(const Message& m) override { unreliable.push_back(m); return true; }
};

TEST_CASE("controller: forwards only while active, and swaps Cmd/Ctrl") {
    FakeSender out;
    ControllerOptions o;
    o.swapCmdCtrl = true;
    Controller c(out, o);
    CHECK_FALSE(c.onKey(4, true));
    CHECK_FALSE(c.onMotion(1, 1));
    CHECK(out.reliable.empty());

    c.activate(0.5);
    REQUIRE(out.reliable.size() == 2);
    CHECK(out.reliable[0].type == Msg::Motion);  // totals sync first
    CHECK(out.reliable[1].type == Msg::Enter);
    CHECK(out.reliable[1].edge == Edge::Left);   // PC on the right: its left edge faces the Mac

    CHECK(c.onKey(keymap::kHidLeftGui, true));
    CHECK(out.reliable.back().hid == keymap::kHidLeftCtrl);
    CHECK(c.onMotion(3, 4));
    CHECK(out.unreliable.back().totalX == 4);  // 1 (while inactive) + 3

    c.deactivate();
    CHECK(out.reliable.back().type == Msg::Exit);
    CHECK_FALSE(c.active());
}

TEST_CASE("controller: reliable sync after the mouse stops") {
    FakeSender out;
    Controller c(out, {});
    c.activate(-1);
    const size_t before = out.reliable.size();
    c.onMotion(5, 0);
    c.tick(Controller::Clock::now());  // too soon
    CHECK(out.reliable.size() == before);
    c.tick(Controller::Clock::now() + std::chrono::milliseconds(100));
    REQUIRE(out.reliable.size() == before + 1);
    CHECK(out.reliable.back().type == Msg::Motion);
    CHECK(out.reliable.back().totalX == 5);
    c.tick(Controller::Clock::now() + std::chrono::milliseconds(200));
    CHECK(out.reliable.size() == before + 1);  // only once
}

TEST_CASE("controller: Leave from the server returns control") {
    FakeSender out;
    Controller c(out, {});
    double along = -1;
    c.onReturnedToMac = [&](double a) { along = a; };
    c.activate(-1);
    c.onServerMessage(leave(65535));
    CHECK_FALSE(c.active());
    CHECK(along == doctest::Approx(1.0));
}

// ---- key maps -----------------------------------------------------------------------

TEST_CASE("keymap: Mac -> HID -> Windows for common keys") {
    // kVK_ANSI_A (0x00) -> HID a (0x04) -> scancode 0x1E
    CHECK(keymap::macToHid(0x00) == 0x04);
    CHECK(keymap::hidToWindows(0x04).scan == 0x1E);
    // kVK_ANSI_Q -> HID q -> 0x10
    CHECK(keymap::hidToWindows(keymap::macToHid(0x0C)).scan == 0x10);
    // Return, Escape, Space
    CHECK(keymap::hidToWindows(keymap::macToHid(0x24)).scan == 0x1C);
    CHECK(keymap::hidToWindows(keymap::macToHid(0x35)).scan == 0x01);
    CHECK(keymap::hidToWindows(keymap::macToHid(0x31)).scan == 0x39);
    // Arrows are extended keys
    const keymap::WinKey left = keymap::hidToWindows(keymap::macToHid(0x7B));
    CHECK(left.scan == 0x4B);
    CHECK(left.extended);
    // Command -> left Windows key
    const keymap::WinKey cmd = keymap::hidToWindows(keymap::macToHid(0x37));
    CHECK(cmd.scan == 0x5B);
    CHECK(cmd.extended);
    // F-keys
    CHECK(keymap::hidToWindows(keymap::macToHid(0x7A)).scan == 0x3B);  // F1
    CHECK(keymap::hidToWindows(keymap::macToHid(0x6F)).scan == 0x58);  // F12
    // fn has no Windows equivalent
    CHECK(keymap::macToHid(0x3F) == 0);
}

TEST_CASE("keymap: every mapped Mac key reaches Windows, and no two keys collide") {
    std::vector<int> seenHid(256, -1);
    int mapped = 0;
    for (int k = 0; k < 128; ++k) {
        const uint16_t hid = keymap::macToHid((uint16_t)k);
        if (!hid) continue;
        ++mapped;
        CHECK_MESSAGE(seenHid[hid] == -1, "Mac keys ", seenHid[hid], " and ", k, " share a HID code");
        seenHid[hid] = k;
        const keymap::WinKey w = keymap::hidToWindows(hid);
        CHECK_MESSAGE((w.scan != 0 || w.vk != 0), "no Windows key for HID ", hid);
    }
    CHECK(mapped > 100);
}

// ---- sha256 -------------------------------------------------------------------------

static std::string hexOf(const std::string& s) {
    auto h = sha256((const uint8_t*)s.data(), s.size());
    return toHex(h.data(), h.size());
}

TEST_CASE("sha256 test vectors (FIPS 180-4)") {
    CHECK(hexOf("") == "E3B0C44298FC1C149AFBF4C8996FB92427AE41E4649B934CA495991B7852B855");
    CHECK(hexOf("abc") == "BA7816BF8F01CFEA414140DE5DAE2223B00361A396177A9CB410FF61F20015AD");
    CHECK(hexOf("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq") ==
          "248D6A61D20638B8E5C026930C3E6039A33CE45964FF2167F6ECEDD419DB06C1");
    CHECK(hexOf(std::string(1000000, 'a')) ==
          "CDC76E5C9914FB9281A1C7E284D73E67F1809A48A497200E046D39CCC7112CD0");
}

TEST_CASE("fingerprint normalisation") {
    CHECK(normalizeFingerprint("ab:cd ef-01\n") == "ABCDEF01");
}
