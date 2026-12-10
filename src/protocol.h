// protocol.h - the QuicKVM wire format, shared by client and server.
//
// Every message is one "frame":   [type: 1 byte] [length: 1 byte] [payload: length bytes]
// All integers are little-endian. The same frame format is used on the reliable
// stream (where frames are concatenated and may arrive split or merged) and in
// datagrams (exactly one frame per datagram).
//
// The length byte lets a receiver skip message types it doesn't know, so a newer
// client can talk to an older server without breaking the stream.
//
// No platform headers here: this file is plain C++ so it can be unit-tested anywhere.
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace proto {

// Bumped when the meaning of an existing message changes.
constexpr uint16_t kVersion = 1;

// "No position" marker for Enter.along: keep the Windows cursor where it is.
constexpr uint16_t kNoPosition = 0xFFFF;

enum class Msg : uint8_t {
    Hello = 1,       // c->s  first message on the stream: protocol version
    Motion = 2,      // c->s  running totals of mouse movement (datagram, or stream as a "sync")
    Button = 3,      // c->s  mouse button down/up, carrying the motion totals at that moment
    Wheel = 4,       // c->s  scroll, in Windows wheel units (120 = one notch)
    Key = 5,         // c->s  key down/up as a USB HID usage code (platform neutral)
    Enter = 6,       // c->s  control moves to Windows
    Exit = 7,        // c->s  control goes back to the Mac (server releases everything)
    Leave = 8,       // s->c  the Windows cursor hit the edge facing the Mac: switch back
    Ping = 9,        // c->s  latency probe (bench), echoed back as Pong
    Pong = 10,       // s->c
};

// Which side of the screen. For Enter: the edge of the *Windows* desktop that faces
// the Mac, so the server knows where "pushing back" should return control.
enum class Edge : uint8_t { None = 0, Left = 1, Right = 2, Top = 3, Bottom = 4 };

enum class Button : uint8_t { Left = 0, Right = 1, Middle = 2, Back = 3, Forward = 4 };
constexpr int kButtonCount = 5;

// One decoded message. A plain struct with a field for everything keeps the code
// simple; each message type only uses the fields listed next to it.
struct Message {
    Msg type = Msg::Hello;
    uint16_t version = 0;                     // Hello
    uint32_t seq = 0;                         // Motion, Button
    int32_t totalX = 0, totalY = 0;           // Motion, Button
    uint8_t button = 0;                       // Button
    bool down = false;                        // Button, Key
    int16_t wheelX = 0, wheelY = 0;           // Wheel
    uint16_t hid = 0;                         // Key
    Edge edge = Edge::None;                   // Enter
    uint16_t along = kNoPosition;             // Enter, Leave: 0..65535 position along the edge
    uint32_t pingId = 0;                      // Ping, Pong
    uint64_t timestamp = 0;                   // Ping, Pong (sender's clock, echoed unchanged)
};

// Helpers to build messages without filling the struct by hand.
Message hello();
Message motion(uint32_t seq, int32_t totalX, int32_t totalY);
Message button(uint32_t seq, int32_t totalX, int32_t totalY, Button b, bool down);
Message wheel(int16_t dx, int16_t dy);
Message key(uint16_t hid, bool down);
Message enter(Edge edge, uint16_t along);
Message exitControl();
Message leave(uint16_t along);
Message ping(uint32_t id, uint64_t timestamp);
Message pong(uint32_t id, uint64_t timestamp);

// Appends one frame for `m` to `out`.
void encode(const Message& m, std::vector<uint8_t>& out);
std::vector<uint8_t> encode(const Message& m);

// Result of decoding one frame's payload.
enum class DecodeResult { Ok, Unknown, Malformed };

// Decodes exactly one complete frame (a datagram). Unknown = valid frame of a type
// we don't know (skip it); Malformed = broken framing or wrong payload size.
DecodeResult decodeFrame(const uint8_t* data, size_t len, Message& out);

// Reassembles frames from a byte stream. QUIC streams are ordered and reliable but
// have no message boundaries: one RECEIVE may hold half a frame, or three frames.
class StreamDecoder {
public:
    void feed(const uint8_t* data, size_t len);

    // Pops the next complete, known message. Unknown types are skipped silently.
    // Returns false when no complete message is buffered (or after an error).
    bool next(Message& out);

    // True once the stream contained a malformed frame; the connection should be closed.
    bool failed() const { return failed_; }

private:
    std::vector<uint8_t> buffer_;
    size_t readPos_ = 0;
    bool failed_ = false;
};

// Server-side bookkeeping for the "running total" motion trick.
//
// The client never sends "moved by (dx, dy)". It sends "total movement since the
// connection started is (X, Y)", numbered with a sequence number. The server applies
// the difference from the last total it saw. So:
//  - a LOST datagram costs nothing: the next one carries the movement too;
//  - a LATE (reordered) datagram is recognised by its older sequence number and ignored;
//  - a click on the reliable stream carries the totals as well, so the cursor is put in
//    the right place before the click even if the last motion datagrams were lost.
// Totals and sequence numbers are allowed to wrap around: differences are computed
// with unsigned arithmetic, which is exact modulo 2^32.
class MotionTracker {
public:
    // If (seq, x, y) is newer than anything seen, stores it, sets the movement to
    // apply in dx/dy and returns true. Otherwise returns false (stale sample).
    bool update(uint32_t seq, int32_t x, int32_t y, int32_t& dx, int32_t& dy);

private:
    uint32_t seq_ = 0;  // the client starts numbering at 1
    int32_t x_ = 0, y_ = 0;
};

// Builds the sending side of the running totals (client).
class MotionSender {
public:
    explicit MotionSender(double speed = 1.0) : speed_(speed) {}

    // Adds a movement (may be fractional after scaling) and returns the Motion
    // message to send. Sub-pixel remainders are kept, not lost.
    Message add(double dx, double dy);

    // The latest totals again, e.g. as a reliable "sync" after the mouse stops.
    Message current() const { return motion(seq_, totalX(), totalY()); }
    uint32_t seq() const { return seq_; }
    int32_t totalX() const;
    int32_t totalY() const;

private:
    double speed_;
    double accX_ = 0, accY_ = 0;
    uint32_t seq_ = 0;
};

}  // namespace proto
