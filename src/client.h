// client.h - QUIC client: connects to the server and sends input events.
#pragma once

#include "quic_common.h"

#include <condition_variable>
#include <cstddef>
#include <mutex>
#include <string>

class QuicClient {
public:
    QuicClient() = default;
    ~QuicClient() { close(); }
    QuicClient(const QuicClient&) = delete;
    QuicClient& operator=(const QuicClient&) = delete;

    // Connects and opens the "input" stream. Blocks until the handshake is done
    // and datagrams are usable, or fails after a timeout.
    bool connect(HQUIC registration, const std::string& host, uint16_t port);

    // Reliable, in-order bytes on the input stream.
    bool sendStream(const void* data, size_t len);

    // One unreliable datagram (may be lost; never retransmitted).
    bool sendDatagram(const void* data, size_t len);

    // Graceful close: stream -> connection -> configuration. Safe to call twice.
    void close();

private:
    static QUIC_STATUS QUIC_API onConnectionEvent(HQUIC connection, void* context,
                                                  QUIC_CONNECTION_EVENT* event);
    static QUIC_STATUS QUIC_API onStreamEvent(HQUIC stream, void* context,
                                              QUIC_STREAM_EVENT* event);

    HQUIC configuration_ = nullptr;
    HQUIC connection_ = nullptr;
    HQUIC inputStream_ = nullptr;

    // State changed by MsQuic callbacks and waited on by our thread.
    std::mutex mutex_;
    std::condition_variable changed_;
    bool connected_ = false;
    bool datagramsReady_ = false;   // the server allowed datagrams
    bool connectionDone_ = false;   // SHUTDOWN_COMPLETE seen
};

// `quickvm client <ip>`: Phase 1 hello.
int runClient(const std::string& host, uint16_t port);
