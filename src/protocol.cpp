// protocol.cpp - see protocol.h.
#include "protocol.h"

#include <cmath>
#include <cstring>

namespace proto {

// ---- Message builders ---------------------------------------------------------

Message hello() {
    Message m;
    m.type = Msg::Hello;
    m.version = kVersion;
    return m;
}

Message motion(uint32_t seq, int32_t totalX, int32_t totalY) {
    Message m;
    m.type = Msg::Motion;
    m.seq = seq;
    m.totalX = totalX;
    m.totalY = totalY;
    return m;
}

Message button(uint32_t seq, int32_t totalX, int32_t totalY, Button b, bool down) {
    Message m = motion(seq, totalX, totalY);
    m.type = Msg::Button;
    m.button = (uint8_t)b;
    m.down = down;
    return m;
}

Message wheel(int16_t dx, int16_t dy) {
    Message m;
    m.type = Msg::Wheel;
    m.wheelX = dx;
    m.wheelY = dy;
    return m;
}

Message key(uint16_t hid, bool down) {
    Message m;
    m.type = Msg::Key;
    m.hid = hid;
    m.down = down;
    return m;
}

Message enter(Edge edge, uint16_t along) {
    Message m;
    m.type = Msg::Enter;
    m.edge = edge;
    m.along = along;
    return m;
}

Message exitControl() {
    Message m;
    m.type = Msg::Exit;
    return m;
}

Message leave(uint16_t along) {
    Message m;
    m.type = Msg::Leave;
    m.along = along;
    return m;
}

Message ping(uint32_t id, uint64_t timestamp) {
    Message m;
    m.type = Msg::Ping;
    m.pingId = id;
    m.timestamp = timestamp;
    return m;
}

Message pong(uint32_t id, uint64_t timestamp) {
    Message m = ping(id, timestamp);
    m.type = Msg::Pong;
    return m;
}

// ---- Little-endian writer / reader -------------------------------------------

namespace {

struct Writer {
    std::vector<uint8_t>& out;
    void u8(uint8_t v) { out.push_back(v); }
    void u16(uint16_t v) {
        u8((uint8_t)v);
        u8((uint8_t)(v >> 8));
    }
    void u32(uint32_t v) {
        u16((uint16_t)v);
        u16((uint16_t)(v >> 16));
    }
    void u64(uint64_t v) {
        u32((uint32_t)v);
        u32((uint32_t)(v >> 32));
    }
};

struct Reader {
    const uint8_t* p;
    uint8_t u8() { return *p++; }
    uint16_t u16() {
        uint16_t lo = u8();
        return (uint16_t)(lo | (u8() << 8));
    }
    uint32_t u32() {
        uint32_t lo = u16();
        return lo | ((uint32_t)u16() << 16);
    }
    uint64_t u64() {
        uint64_t lo = u32();
        return lo | ((uint64_t)u32() << 32);
    }
};

// Payload size of each known message type, or -1 if the type is unknown.
// Fixed sizes make validation trivial: a wrong size is a malformed frame.
int payloadSize(Msg type) {
    switch (type) {
    case Msg::Hello: return 2;        // version
    case Msg::Motion: return 12;      // seq, totalX, totalY
    case Msg::Button: return 14;      // seq, totalX, totalY, button, down
    case Msg::Wheel: return 4;        // dx, dy
    case Msg::Key: return 3;          // hid, down
    case Msg::Enter: return 3;        // edge, along
    case Msg::Exit: return 0;
    case Msg::Leave: return 2;        // along
    case Msg::Ping:
    case Msg::Pong: return 12;        // id, timestamp
    }
    return -1;
}

}  // namespace

void encode(const Message& m, std::vector<uint8_t>& out) {
    Writer w{out};
    w.u8((uint8_t)m.type);
    w.u8((uint8_t)payloadSize(m.type));
    switch (m.type) {
    case Msg::Hello:
        w.u16(m.version);
        break;
    case Msg::Motion:
    case Msg::Button:
        w.u32(m.seq);
        w.u32((uint32_t)m.totalX);
        w.u32((uint32_t)m.totalY);
        if (m.type == Msg::Button) {
            w.u8(m.button);
            w.u8(m.down ? 1 : 0);
        }
        break;
    case Msg::Wheel:
        w.u16((uint16_t)m.wheelX);
        w.u16((uint16_t)m.wheelY);
        break;
    case Msg::Key:
        w.u16(m.hid);
        w.u8(m.down ? 1 : 0);
        break;
    case Msg::Enter:
        w.u8((uint8_t)m.edge);
        w.u16(m.along);
        break;
    case Msg::Exit:
        break;
    case Msg::Leave:
        w.u16(m.along);
        break;
    case Msg::Ping:
    case Msg::Pong:
        w.u32(m.pingId);
        w.u64(m.timestamp);
        break;
    }
}

std::vector<uint8_t> encode(const Message& m) {
    std::vector<uint8_t> out;
    encode(m, out);
    return out;
}

DecodeResult decodeFrame(const uint8_t* data, size_t len, Message& out) {
    if (len < 2) return DecodeResult::Malformed;
    const Msg type = (Msg)data[0];
    const size_t payloadLen = data[1];
    if (len != 2 + payloadLen) return DecodeResult::Malformed;

    const int expected = payloadSize(type);
    if (expected < 0) return DecodeResult::Unknown;
    if ((size_t)expected != payloadLen) return DecodeResult::Malformed;

    Message m;
    m.type = type;
    Reader r{data + 2};
    switch (type) {
    case Msg::Hello:
        m.version = r.u16();
        break;
    case Msg::Motion:
    case Msg::Button:
        m.seq = r.u32();
        m.totalX = (int32_t)r.u32();
        m.totalY = (int32_t)r.u32();
        if (type == Msg::Button) {
            m.button = r.u8();
            m.down = r.u8() != 0;
            if (m.button >= kButtonCount) return DecodeResult::Malformed;
        }
        break;
    case Msg::Wheel:
        m.wheelX = (int16_t)r.u16();
        m.wheelY = (int16_t)r.u16();
        break;
    case Msg::Key:
        m.hid = r.u16();
        m.down = r.u8() != 0;
        break;
    case Msg::Enter:
        m.edge = (Edge)r.u8();
        m.along = r.u16();
        if ((uint8_t)m.edge > (uint8_t)Edge::Bottom) return DecodeResult::Malformed;
        break;
    case Msg::Exit:
        break;
    case Msg::Leave:
        m.along = r.u16();
        break;
    case Msg::Ping:
    case Msg::Pong:
        m.pingId = r.u32();
        m.timestamp = r.u64();
        break;
    }
    out = m;
    return DecodeResult::Ok;
}

// ---- StreamDecoder -------------------------------------------------------------

void StreamDecoder::feed(const uint8_t* data, size_t len) {
    if (failed_) return;
    // Drop bytes already consumed before growing the buffer, so it stays small.
    if (readPos_ > 0) {
        buffer_.erase(buffer_.begin(), buffer_.begin() + (std::ptrdiff_t)readPos_);
        readPos_ = 0;
    }
    buffer_.insert(buffer_.end(), data, data + len);
}

bool StreamDecoder::next(Message& out) {
    while (!failed_) {
        const size_t available = buffer_.size() - readPos_;
        if (available < 2) return false;  // header not complete yet
        const size_t frameLen = 2 + buffer_[readPos_ + 1];
        if (available < frameLen) return false;  // payload not complete yet

        DecodeResult r = decodeFrame(&buffer_[readPos_], frameLen, out);
        readPos_ += frameLen;
        if (r == DecodeResult::Ok) return true;
        if (r == DecodeResult::Malformed) failed_ = true;
        // Unknown: skip this frame and look at the next one.
    }
    return false;
}

// ---- Motion ----------------------------------------------------------------------

bool MotionTracker::update(uint32_t seq, int32_t x, int32_t y, int32_t& dx, int32_t& dy) {
    // "Is seq newer than seq_?" with wrap-around: the signed distance must be positive.
    if ((int32_t)(seq - seq_) <= 0) return false;
    dx = (int32_t)((uint32_t)x - (uint32_t)x_);
    dy = (int32_t)((uint32_t)y - (uint32_t)y_);
    seq_ = seq;
    x_ = x;
    y_ = y;
    return true;
}

// Rounds the exact accumulated total and wraps it into 32 bits.
static int32_t wrapTotal(double total) {
    return (int32_t)(uint32_t)(int64_t)std::llround(total);
}

int32_t MotionSender::totalX() const { return wrapTotal(accX_); }
int32_t MotionSender::totalY() const { return wrapTotal(accY_); }

Message MotionSender::add(double dx, double dy) {
    accX_ += dx * speed_;
    accY_ += dy * speed_;
    ++seq_;
    return current();
}

}  // namespace proto
