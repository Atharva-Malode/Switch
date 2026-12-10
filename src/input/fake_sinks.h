// fake_sinks.h - InputSinks that don't touch the real mouse or keyboard.
//  - RecordingSink: simulates a 1920x1080 desktop and records every event as text.
//    Used by the unit tests and by `quickvm selftest`.
//  - LogSink: prints events. Used when the server runs somewhere without an
//    injector (macOS/Linux), so the protocol can still be watched end to end.
#pragma once

#include "input/input_sink.h"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <mutex>
#include <string>
#include <vector>

class RecordingSink : public InputSink {
public:
    static constexpr int kWidth = 1920, kHeight = 1080;

    void moveBy(int dx, int dy) override {
        std::lock_guard<std::mutex> lock(mutex_);
        x = std::clamp(x + dx, 0, kWidth - 1);
        y = std::clamp(y + dy, 0, kHeight - 1);
        movedX += dx;
        movedY += dy;
    }
    void moveToEdge(proto::Edge edge, double along) override {
        std::lock_guard<std::mutex> lock(mutex_);
        const int ax = (int)std::lround(along * (kWidth - 1));
        const int ay = (int)std::lround(along * (kHeight - 1));
        switch (edge) {
        case proto::Edge::Left: x = 0; y = ay; break;
        case proto::Edge::Right: x = kWidth - 1; y = ay; break;
        case proto::Edge::Top: x = ax; y = 0; break;
        case proto::Edge::Bottom: x = ax; y = kHeight - 1; break;
        case proto::Edge::None: break;
        }
        events.push_back("edge");
    }
    void cursorPosition(double& fx, double& fy) override {
        std::lock_guard<std::mutex> lock(mutex_);
        fx = double(x) / (kWidth - 1);
        fy = double(y) / (kHeight - 1);
    }
    void button(proto::Button b, bool down) override {
        record("button " + std::to_string((int)b) + (down ? " down" : " up"));
    }
    void wheel(int dx, int dy) override {
        record("wheel " + std::to_string(dx) + " " + std::to_string(dy));
    }
    void key(uint16_t hid, bool down) override {
        record("key " + std::to_string(hid) + (down ? " down" : " up"));
    }
    void releaseAll() override { record("releaseAll"); }

    std::vector<std::string> snapshot() {
        std::lock_guard<std::mutex> lock(mutex_);
        return events;
    }

    int x = kWidth / 2, y = kHeight / 2;
    long long movedX = 0, movedY = 0;  // sum of all deltas, before clamping
    std::vector<std::string> events;

private:
    void record(const std::string& e) {
        std::lock_guard<std::mutex> lock(mutex_);
        events.push_back(e);
    }
    std::mutex mutex_;
};

class LogSink : public InputSink {
public:
    void moveBy(int dx, int dy) override { x_ += dx; y_ += dy; }
    void moveToEdge(proto::Edge, double along) override {
        std::cout << "[input] cursor placed at edge, along=" << along << "\n";
    }
    void cursorPosition(double& fx, double& fy) override { fx = fy = 0.5; }
    void button(proto::Button b, bool down) override {
        std::cout << "[input] button " << (int)b << (down ? " down" : " up") << " (moved "
                  << x_ << "," << y_ << ")\n";
    }
    void wheel(int dx, int dy) override { std::cout << "[input] wheel " << dx << "," << dy << "\n"; }
    void key(uint16_t hid, bool down) override {
        std::cout << "[input] key 0x" << std::hex << hid << std::dec << (down ? " down" : " up") << "\n";
    }
    void releaseAll() override { std::cout << "[input] release all\n"; }

private:
    long long x_ = 0, y_ = 0;
};
