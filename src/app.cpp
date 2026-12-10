// app.cpp - client, demo and selftest modes. See app.h.
#include "app.h"

#include "client.h"
#include "input/fake_sinks.h"
#include "server.h"

#ifdef __APPLE__
#include "input/capture_mac.h"
#endif

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <iostream>
#include <thread>

using Clock = std::chrono::steady_clock;

static void sleepMs(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }

// ---- client -----------------------------------------------------------------------

int runClient(const AppOptions& opt) {
#ifndef __APPLE__
    (void)opt;
    std::cerr << "`quickvm client` captures the Mac's keyboard and mouse, so it only runs on macOS.\n"
                 "To test the connection from this machine, use:  quickvm demo <server-ip>\n";
    return 1;
#else
    QuicLibrary lib;
    if (!lib.open()) return 1;
    installStopHandler();

    // One pass of this loop is one connection. If it drops (Wi-Fi blip, PC asleep),
    // control returns to the Mac and we try again until Ctrl+C.
    while (!stopRequested()) {
        QuicClient client;
        Controller controller(client, opt.controller);
        MacCapture capture(controller);
        client.onMessage = [&controller](const proto::Message& m) { controller.onServerMessage(m); };
        controller.onReturnedToMac = [&capture](double along) { capture.returnToMac(along); };

        if (!client.connect(lib.registration(), opt.host, opt.port, opt.pin)) {
            client.close();
            if (client.pinRejected()) return 1;  // retrying would just fail again
            std::cout << "[client] retrying in 2 s (Ctrl+C to quit)\n";
            for (int i = 0; i < 20 && !stopRequested(); ++i) sleepMs(100);
            continue;
        }
        if (!capture.start()) {
            client.close();
            return 1;
        }
        std::cout << "[client] move the pointer off the "
                  << (opt.controller.windowsSide == proto::Edge::Left ? "left"
                      : opt.controller.windowsSide == proto::Edge::Top ? "top"
                      : opt.controller.windowsSide == proto::Edge::Bottom ? "bottom"
                                                                          : "right")
                  << " edge of the screen, or press Ctrl+Option+K, to control Windows.\n"
                  << "[client] (while controlling Windows, Ctrl+C goes to Windows: switch back first)\n";

        while (!stopRequested() && client.alive()) {
            controller.tick(Clock::now());
            sleepMs(5);
        }

        // Give the Mac its input back before anything else.
        capture.stop();
        if (client.alive()) controller.deactivate();
        client.close();  // after this no callback can reach `controller` or `capture`
        if (!stopRequested()) {
            std::cout << "[client] connection lost, reconnecting in 2 s\n";
            for (int i = 0; i < 20 && !stopRequested(); ++i) sleepMs(100);
        }
    }
    lib.close();
    return 0;
#endif
}

// ---- demo -------------------------------------------------------------------------

int runDemo(const AppOptions& opt) {
    QuicLibrary lib;
    if (!lib.open()) return 1;
    int rc = 1;
    {
        QuicClient client;
        Controller controller(client, opt.controller);
        if (client.connect(lib.registration(), opt.host, opt.port, opt.pin)) {
            controller.activate(-1);
            std::cout << "[demo] moving the server's cursor in a circle for 2 s\n";
            const double radius = 150, steps = 200;
            double prevX = radius, prevY = 0;
            for (int i = 1; i <= steps; ++i) {
                const double a = 2 * 3.14159265358979 * i / steps;
                const double x = radius * std::cos(a), y = radius * std::sin(a);
                controller.onMotion(x - prevX, y - prevY);
                prevX = x;
                prevY = y;
                controller.tick(Clock::now());
                sleepMs(10);
            }
            sleepMs(50);
            controller.tick(Clock::now());  // final reliable sync
            controller.deactivate();
            std::cout << "[demo] done\n";
            rc = 0;
        }
        client.close();
    }
    lib.close();
    return rc;
}

// ---- selftest ---------------------------------------------------------------------

namespace {

int g_failures = 0;

void check(bool ok, const std::string& what) {
    std::cout << (ok ? "  PASS  " : "  FAIL  ") << what << "\n";
    if (!ok) ++g_failures;
}

// Waits up to `ms` for cond() to become true.
template <typename F>
bool waitFor(F cond, int ms = 3000) {
    auto deadline = Clock::now() + std::chrono::milliseconds(ms);
    while (Clock::now() < deadline) {
        if (cond()) return true;
        sleepMs(5);
    }
    return cond();
}

bool contains(const std::vector<std::string>& events, const std::string& e) {
    return std::find(events.begin(), events.end(), e) != events.end();
}

}  // namespace

int runSelfTest(const AppOptions& opt) {
    QuicLibrary lib;
    if (!lib.open()) return 1;

    RecordingSink sink;
    QuicServer server;
    if (!server.start(lib.registration(), opt.cert, opt.port, sink)) return 1;

    std::string fingerprint;
    std::cout << "[selftest] 1) input over the real QUIC connection\n";
    {
        QuicClient client;
        ControllerOptions copts;
        copts.windowsSide = proto::Edge::Right;  // so the PC's left edge returns to the Mac
        Controller controller(client, copts);
        std::atomic<bool> returned{false};
        client.onMessage = [&controller](const proto::Message& m) { controller.onServerMessage(m); };
        controller.onReturnedToMac = [&returned](double) { returned = true; };

        const bool connected = client.connect(lib.registration(), "127.0.0.1", opt.port, "");
        check(connected, "client connects and sends Hello");
        fingerprint = client.serverFingerprint();
        check(fingerprint.size() == 64, "client saw the server certificate's SHA-256");

        if (connected) {
            // Input before Enter must be ignored.
            controller.onKey(0x04, true);
            controller.activate(-1);
            for (int i = 0; i < 100; ++i) controller.onMotion(3, -2);  // 100 datagrams
            sleepMs(50);
            controller.tick(Clock::now());  // the reliable sync after the mouse stops
            controller.onButton(proto::Button::Left, true);
            controller.onButton(proto::Button::Left, false);
            controller.onKey(0x04, true);   // HID 'a'
            controller.onKey(0x04, false);
            controller.onWheel(0, 120);

            waitFor([&] { return contains(sink.snapshot(), "wheel 0 120"); });
            check(sink.movedX == 300 && sink.movedY == -200,
                  "motion totals arrive exactly (moved " + std::to_string(sink.movedX) + "," +
                      std::to_string(sink.movedY) + ", expected 300,-200)");
            const auto events = sink.snapshot();
            check(events.size() >= 5 && events[0] == "button 0 down" && events[1] == "button 0 up" &&
                      events[2] == "key 4 down" && events[3] == "key 4 up",
                  "clicks and keys arrive in order, and nothing before Enter");

            // Push hard against the PC's left edge: control must come back to the "Mac".
            controller.onMotion(-5000, 0);
            sleepMs(50);
            controller.tick(Clock::now());
            check(waitFor([&] { return returned.load(); }), "edge return: server sends Leave");
            check(!controller.active(), "client is back in local mode after Leave");
            check(contains(sink.snapshot(), "releaseAll"), "server released everything on Leave");

            // While inactive, input is not forwarded.
            const size_t before = sink.snapshot().size();
            controller.onKey(0x05, true);
            sleepMs(100);
            check(sink.snapshot().size() == before, "no input is injected after control left");
        }
        client.close();
    }

    std::cout << "[selftest] 2) certificate pinning\n";
    {
        QuicClient client;
        const bool ok = client.connect(lib.registration(), "127.0.0.1", opt.port,
                                       std::string(64, '0'));
        check(!ok && client.pinRejected(), "a wrong pin is refused");
        client.close();
    }
    {
        QuicClient client;
        check(client.connect(lib.registration(), "127.0.0.1", opt.port, fingerprint),
              "the right pin is accepted");
        client.close();
    }

    server.stop();
    lib.close();
    std::cout << (g_failures == 0 ? "SELFTEST PASSED" : "SELFTEST FAILED") << "\n";
    return g_failures == 0 ? 0 : 1;
}
