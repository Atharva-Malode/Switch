// bench.cpp - `quickvm bench <ip>`: measures round-trip time on both channels.
//
// Sends Ping messages alternately on the reliable stream and as datagrams; the
// server echoes each as a Pong on the same channel. The Ping carries our own send
// time, so the RTT is just "now - timestamp" when the Pong comes back (only our
// clock is used, so the two machines' clocks don't need to agree).
//
// On a clean network both channels are about the same. The difference shows under
// packet loss: a lost stream packet must be retransmitted and holds up everything
// behind it (head-of-line blocking), while a lost datagram is simply gone.
#include "app.h"

#include "client.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <iostream>
#include <mutex>
#include <thread>
#include <vector>

using Clock = std::chrono::steady_clock;

static uint64_t nowUs() {
    return (uint64_t)std::chrono::duration_cast<std::chrono::microseconds>(
               Clock::now().time_since_epoch())
        .count();
}

static constexpr uint32_t kDatagramBit = 0x80000000u;  // marks datagram pings

static void report(const char* name, std::vector<double> rtts, int sent) {
    if (rtts.empty()) {
        std::printf("  %-9s no replies (%d sent)\n", name, sent);
        return;
    }
    std::sort(rtts.begin(), rtts.end());
    auto pct = [&](double p) { return rtts[(size_t)(p * (rtts.size() - 1))]; };
    std::printf("  %-9s n=%-5zu lost=%-4d min %6.2f  p50 %6.2f  p90 %6.2f  p99 %6.2f  max %6.2f ms\n",
                name, rtts.size(), sent - (int)rtts.size(), rtts.front(), pct(0.5), pct(0.9),
                pct(0.99), rtts.back());
}

int runBench(const AppOptions& opt) {
    QuicLibrary lib;
    if (!lib.open()) return 1;

    std::mutex mutex;
    std::vector<double> streamRtt, datagramRtt;
    int rc = 1;
    {
        QuicClient client;
        client.onMessage = [&](const proto::Message& m) {
            if (m.type != proto::Msg::Pong) return;
            const double ms = (nowUs() - m.timestamp) / 1000.0;
            std::lock_guard<std::mutex> lock(mutex);
            (m.pingId & kDatagramBit ? datagramRtt : streamRtt).push_back(ms);
        };
        if (client.connect(lib.registration(), opt.host, opt.port, opt.pin)) {
            std::cout << "[bench] " << opt.count << " pings per channel, one every 5 ms...\n";
            for (int i = 0; i < opt.count; ++i) {
                client.sendReliable(proto::ping((uint32_t)i, nowUs()));
                client.sendUnreliable(proto::ping((uint32_t)i | kDatagramBit, nowUs()));
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
            }
            std::this_thread::sleep_for(std::chrono::seconds(1));  // let the last replies arrive
            rc = 0;
        }
        client.close();  // no more callbacks after this
    }
    lib.close();
    if (rc == 0) {
        std::cout << "[bench] round-trip times:\n";
        report("stream", streamRtt, opt.count);
        report("datagram", datagramRtt, opt.count);
    }
    return rc;
}
