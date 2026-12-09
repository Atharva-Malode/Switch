// server.h - QUIC server: listens for the client, receives input events.
#pragma once

#include "quic_common.h"

#include <atomic>
#include <condition_variable>
#include <mutex>
#include <set>

class QuicServer {
public:
    // Opens the configuration (loads the certificate) and starts listening on `port`.
    bool start(HQUIC registration, const CertOptions& cert, uint16_t port);

    // Shuts down every connection, then the listener, then the configuration.
    void stop();

    // Counters, so selftest can check that messages arrived.
    std::atomic<int> streamMessages{0};
    std::atomic<int> datagrams{0};

private:
    struct Connection;  // per-connection state (defined in server.cpp)
    struct Stream;      // per-stream state

    static QUIC_STATUS QUIC_API onListenerEvent(HQUIC listener, void* context,
                                                QUIC_LISTENER_EVENT* event);
    static QUIC_STATUS QUIC_API onConnectionEvent(HQUIC connection, void* context,
                                                  QUIC_CONNECTION_EVENT* event);
    static QUIC_STATUS QUIC_API onStreamEvent(HQUIC stream, void* context,
                                              QUIC_STREAM_EVENT* event);

    HQUIC configuration_ = nullptr;
    HQUIC listener_ = nullptr;

    // Live connections, so stop() can shut them down and wait for them.
    std::mutex mutex_;
    std::condition_variable connectionsChanged_;
    std::set<HQUIC> connections_;
    std::atomic<bool> stopping_{false};
};

// `quickvm server`: runs until Ctrl+C.
int runServer(const CertOptions& cert, uint16_t port);
