// client.cpp - QUIC client. Like the server, it is event-driven: MsQuic calls
// onConnectionEvent / onStreamEvent on its worker threads, and our own thread
// waits on a condition variable for the state it needs.
#include "client.h"

#include <chrono>
#include <iostream>

bool QuicClient::connect(HQUIC registration, const std::string& host, uint16_t port) {
    configuration_ = openClientConfiguration(registration);
    if (!configuration_) return false;

    // Create the connection object; nothing goes on the network yet.
    if (!quicOk(MsQuic->ConnectionOpen(registration, onConnectionEvent, this, &connection_),
                "ConnectionOpen"))
        return false;

    // Start the handshake. This returns immediately; CONNECTED arrives later.
    if (!quicOk(MsQuic->ConnectionStart(connection_, configuration_, QUIC_ADDRESS_FAMILY_UNSPEC,
                                        host.c_str(), port),
                "ConnectionStart"))
        return false;

    {
        std::unique_lock<std::mutex> lock(mutex_);
        bool ready = changed_.wait_for(lock, std::chrono::seconds(5), [this] {
            return (connected_ && datagramsReady_) || connectionDone_;
        });
        if (!ready || !connected_ || !datagramsReady_) {
            std::cerr << "[client] could not connect to " << host << ":" << port << "\n";
            return false;
        }
    }
    std::cout << "[client] connected to " << host << ":" << port << "\n";

    // Open the reliable "input" stream (bidirectional, so the server could reply).
    if (!quicOk(MsQuic->StreamOpen(connection_, QUIC_STREAM_OPEN_FLAG_NONE, onStreamEvent, this,
                                   &inputStream_),
                "StreamOpen(input)"))
        return false;
    // IMMEDIATE: tell the server about the stream now, not on the first send.
    if (!quicOk(MsQuic->StreamStart(inputStream_, QUIC_STREAM_START_FLAG_IMMEDIATE),
                "StreamStart(input)")) {
        MsQuic->StreamClose(inputStream_);
        inputStream_ = nullptr;
        return false;
    }
    return true;
}

bool QuicClient::sendStream(const void* data, size_t len) {
    // Hold the lock so the stream can't be closed by a callback while we send.
    std::lock_guard<std::mutex> lock(mutex_);
    if (!inputStream_) return false;
    SendBuffer* buf = SendBuffer::make(data, len);
    // The SendBuffer pointer is the "client context": it comes back in SEND_COMPLETE.
    QUIC_STATUS status =
        MsQuic->StreamSend(inputStream_, &buf->quic, 1, QUIC_SEND_FLAG_NONE, buf);
    if (!quicOk(status, "StreamSend")) {
        delete buf;  // MsQuic never took it
        return false;
    }
    return true;
}

bool QuicClient::sendDatagram(const void* data, size_t len) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!connection_ || connectionDone_) return false;
    SendBuffer* buf = SendBuffer::make(data, len);
    QUIC_STATUS status =
        MsQuic->DatagramSend(connection_, &buf->quic, 1, QUIC_SEND_FLAG_NONE, buf);
    if (!quicOk(status, "DatagramSend")) {
        delete buf;
        return false;
    }
    return true;
}

void QuicClient::close() {
    std::unique_lock<std::mutex> lock(mutex_);

    // 1) Stream: graceful shutdown sends a FIN after any queued data, so the
    //    server still receives everything we sent. Wait for it to finish.
    if (inputStream_) {
        MsQuic->StreamShutdown(inputStream_, QUIC_STREAM_SHUTDOWN_FLAG_GRACEFUL, 0);
        changed_.wait_for(lock, std::chrono::seconds(2), [this] { return !inputStream_; });
    }
    // 2) Connection: shut down, wait for SHUTDOWN_COMPLETE, then close the handle.
    if (connection_) {
        if (!connectionDone_)
            MsQuic->ConnectionShutdown(connection_, QUIC_CONNECTION_SHUTDOWN_FLAG_NONE, 0);
        changed_.wait_for(lock, std::chrono::seconds(3), [this] { return connectionDone_; });
        HQUIC c = connection_;
        connection_ = nullptr;
        lock.unlock();  // ConnectionClose may deliver final events; don't hold our lock
        MsQuic->ConnectionClose(c);
        lock.lock();
    }
    // 3) Configuration.
    if (configuration_) {
        MsQuic->ConfigurationClose(configuration_);
        configuration_ = nullptr;
    }
}

QUIC_STATUS QUIC_API QuicClient::onConnectionEvent(HQUIC, void* context,
                                                   QUIC_CONNECTION_EVENT* event) {
    auto* self = (QuicClient*)context;
    switch (event->Type) {
    case QUIC_CONNECTION_EVENT_CONNECTED: {
        std::lock_guard<std::mutex> lock(self->mutex_);
        self->connected_ = true;
        self->changed_.notify_all();
        break;
    }
    case QUIC_CONNECTION_EVENT_DATAGRAM_STATE_CHANGED: {
        // Datagrams can only be sent once the peer has said it accepts them.
        std::lock_guard<std::mutex> lock(self->mutex_);
        self->datagramsReady_ = event->DATAGRAM_STATE_CHANGED.SendEnabled;
        self->changed_.notify_all();
        break;
    }
    case QUIC_CONNECTION_EVENT_DATAGRAM_SEND_STATE_CHANGED:
        // Once the datagram's state is final (sent+acked, lost, canceled...),
        // MsQuic no longer needs our buffer.
        if (QUIC_DATAGRAM_SEND_STATE_IS_FINAL(event->DATAGRAM_SEND_STATE_CHANGED.State))
            delete (SendBuffer*)event->DATAGRAM_SEND_STATE_CHANGED.ClientContext;
        break;
    case QUIC_CONNECTION_EVENT_SHUTDOWN_INITIATED_BY_TRANSPORT:
        std::cerr << "[client] connection closed by transport, status 0x" << std::hex
                  << (unsigned long)event->SHUTDOWN_INITIATED_BY_TRANSPORT.Status << std::dec
                  << "\n";
        break;
    case QUIC_CONNECTION_EVENT_SHUTDOWN_INITIATED_BY_PEER:
        std::cerr << "[client] server closed the connection\n";
        break;
    case QUIC_CONNECTION_EVENT_SHUTDOWN_COMPLETE: {
        // We close the handle in close(), on our own thread.
        std::lock_guard<std::mutex> lock(self->mutex_);
        self->connectionDone_ = true;
        self->changed_.notify_all();
        break;
    }
    default:
        break;
    }
    return QUIC_STATUS_SUCCESS;
}

QUIC_STATUS QUIC_API QuicClient::onStreamEvent(HQUIC stream, void* context,
                                               QUIC_STREAM_EVENT* event) {
    auto* self = (QuicClient*)context;
    switch (event->Type) {
    case QUIC_STREAM_EVENT_SEND_COMPLETE:
        // MsQuic is done with this send's buffer.
        delete (SendBuffer*)event->SEND_COMPLETE.ClientContext;
        break;
    case QUIC_STREAM_EVENT_SHUTDOWN_COMPLETE: {
        {
            std::lock_guard<std::mutex> lock(self->mutex_);
            if (self->inputStream_ == stream) self->inputStream_ = nullptr;
            self->changed_.notify_all();
        }
        if (!event->SHUTDOWN_COMPLETE.AppCloseInProgress) MsQuic->StreamClose(stream);
        break;
    }
    default:
        break;
    }
    return QUIC_STATUS_SUCCESS;
}

int runClient(const std::string& host, uint16_t port) {
    QuicLibrary lib;
    if (!lib.open()) return 1;

    int rc = 1;
    {
        QuicClient client;  // destroyed (closed) before lib.close()
        if (client.connect(lib.registration(), host, port)) {
            const std::string text = "hello from the client (input stream)";
            const std::string dgram = "hello from the client (datagram)";
            client.sendDatagram(dgram.data(), dgram.size());
            client.sendStream(text.data(), text.size());
            std::cout << "[client] sent one stream message and one datagram\n";
            rc = 0;
        }
        client.close();
    }
    lib.close();
    return rc;
}
