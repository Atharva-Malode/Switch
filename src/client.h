// client.h - QUIC client: connects to the server and sends input events.
#pragma once

#include "controller.h"
#include "protocol.h"
#include "quic_common.h"

#include <condition_variable>
#include <cstddef>
#include <functional>
#include <mutex>
#include <string>

class QuicClient : public MessageSender {
public:
    QuicClient() = default;
    ~QuicClient() override { close(); }
    QuicClient(const QuicClient&) = delete;
    QuicClient& operator=(const QuicClient&) = delete;

    // Called (on a MsQuic worker thread) for every message from the server, on
    // either channel. Set it before connect(). It is called without any lock held.
    std::function<void(const proto::Message&)> onMessage;

    // Connects, checks the server certificate against `pin` (SHA-256 hex; empty =
    // accept any and print the fingerprint), opens the "input" stream and sends
    // Hello. Blocks until ready, or fails after a timeout.
    bool connect(HQUIC registration, const std::string& host, uint16_t port,
                 const std::string& pin);

    // Reliable, in-order bytes on the input stream.
    bool sendStream(const void* data, size_t len);

    // One unreliable datagram (may be lost; never retransmitted).
    bool sendDatagram(const void* data, size_t len);

    // MessageSender: encode a protocol message and send it on the right channel.
    bool sendReliable(const proto::Message& m) override;
    bool sendUnreliable(const proto::Message& m) override;

    // False once the connection has shut down (server gone, network lost...).
    bool alive();

    // SHA-256 of the server's certificate, as seen during the handshake.
    std::string serverFingerprint();

    // True if connect() failed because the certificate didn't match the pin.
    // Retrying is pointless then.
    bool pinRejected();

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
    std::string pin_;

    // State changed by MsQuic callbacks and waited on by our thread.
    std::mutex mutex_;
    std::condition_variable changed_;
    bool connected_ = false;
    bool datagramsReady_ = false;   // the server allowed datagrams
    bool connectionDone_ = false;   // SHUTDOWN_COMPLETE seen
    bool pinRejected_ = false;
    std::string fingerprint_;

    proto::StreamDecoder decoder_;  // only touched by the stream callback
};
