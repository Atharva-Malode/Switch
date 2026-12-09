// server.cpp - QUIC server. MsQuic is event-driven: we never "read" from a socket.
// Instead MsQuic calls our callbacks on its own worker threads when something happens.
#include "server.h"

#include <chrono>
#include <cstring>
#include <iostream>
#include <string>
#include <thread>

// One accepted client connection.
struct QuicServer::Connection {
    QuicServer* server;
    HQUIC handle;
};

// One stream the client opened on a connection.
struct QuicServer::Stream {
    Connection* connection;
};

bool QuicServer::start(HQUIC registration, const CertOptions& cert, uint16_t port) {
    configuration_ = openServerConfiguration(registration, cert);
    if (!configuration_) return false;

    // A Listener accepts incoming connections; events go to onListenerEvent.
    if (!quicOk(MsQuic->ListenerOpen(registration, onListenerEvent, this, &listener_),
                "ListenerOpen")) {
        stop();
        return false;
    }

    // Listen on all local addresses (IPv4 and IPv6) at the given UDP port.
    QUIC_ADDR address;
    std::memset(&address, 0, sizeof(address));
    QuicAddrSetFamily(&address, QUIC_ADDRESS_FAMILY_UNSPEC);
    QuicAddrSetPort(&address, port);
    if (!quicOk(MsQuic->ListenerStart(listener_, &kAlpn, 1, &address), "ListenerStart")) {
        stop();
        return false;
    }
    std::cout << "[server] listening on UDP port " << port << "\n";
    return true;
}

void QuicServer::stop() {
    stopping_ = true;  // the listener now refuses new connections

    // 1) Connections (their streams are shut down with them).
    {
        std::unique_lock<std::mutex> lock(mutex_);
        for (HQUIC c : connections_)
            MsQuic->ConnectionShutdown(c, QUIC_CONNECTION_SHUTDOWN_FLAG_NONE, 0);
        // Wait until every connection reports SHUTDOWN_COMPLETE (closed in the callback).
        connectionsChanged_.wait_for(lock, std::chrono::seconds(3),
                                     [this] { return connections_.empty(); });
    }
    // 2) Listener. ListenerClose blocks until the listener has fully stopped.
    if (listener_) {
        MsQuic->ListenerClose(listener_);
        listener_ = nullptr;
    }
    // 3) Configuration. (The registration is owned by QuicLibrary and closed last.)
    if (configuration_) {
        MsQuic->ConfigurationClose(configuration_);
        configuration_ = nullptr;
    }
}

QUIC_STATUS QUIC_API QuicServer::onListenerEvent(HQUIC, void* context,
                                                 QUIC_LISTENER_EVENT* event) {
    auto* self = (QuicServer*)context;
    if (event->Type != QUIC_LISTENER_EVENT_NEW_CONNECTION) return QUIC_STATUS_SUCCESS;

    // Returning a failure status here makes MsQuic reject the connection.
    if (self->stopping_) return QUIC_STATUS_CONNECTION_REFUSED;

    HQUIC handle = event->NEW_CONNECTION.Connection;
    auto* conn = new Connection{self, handle};

    // Route this connection's events to onConnectionEvent with our context.
    MsQuic->SetCallbackHandler(handle, (void*)onConnectionEvent, conn);

    // Give the connection our configuration (cert + settings): this lets the
    // TLS handshake continue. Until we do this, the handshake is paused.
    QUIC_STATUS status = MsQuic->ConnectionSetConfiguration(handle, self->configuration_);
    if (!quicOk(status, "ConnectionSetConfiguration")) {
        delete conn;  // MsQuic closes the handle itself when we return failure
        return status;
    }
    std::lock_guard<std::mutex> lock(self->mutex_);
    self->connections_.insert(handle);
    return QUIC_STATUS_SUCCESS;
}

QUIC_STATUS QUIC_API QuicServer::onConnectionEvent(HQUIC handle, void* context,
                                                   QUIC_CONNECTION_EVENT* event) {
    auto* conn = (Connection*)context;
    QuicServer* self = conn->server;

    switch (event->Type) {
    case QUIC_CONNECTION_EVENT_CONNECTED:
        std::cout << "[server] client connected (TLS 1.3 handshake done)\n";
        break;

    case QUIC_CONNECTION_EVENT_SHUTDOWN_INITIATED_BY_TRANSPORT:
        // The transport closed it: idle timeout, handshake failure, network error...
        std::cout << "[server] connection closed by transport, status 0x" << std::hex
                  << (unsigned long)event->SHUTDOWN_INITIATED_BY_TRANSPORT.Status << std::dec
                  << "\n";
        break;

    case QUIC_CONNECTION_EVENT_SHUTDOWN_INITIATED_BY_PEER:
        std::cout << "[server] client closed the connection\n";
        break;

    case QUIC_CONNECTION_EVENT_SHUTDOWN_COMPLETE:
        // Last event for this connection: now it is safe to close the handle.
        {
            std::lock_guard<std::mutex> lock(self->mutex_);
            self->connections_.erase(handle);
        }
        self->connectionsChanged_.notify_all();
        if (!event->SHUTDOWN_COMPLETE.AppCloseInProgress) MsQuic->ConnectionClose(handle);
        delete conn;
        break;

    case QUIC_CONNECTION_EVENT_PEER_STREAM_STARTED: {
        // The client opened a stream. Give it a context and our stream callback.
        auto* stream = new Stream{conn};
        MsQuic->SetCallbackHandler(event->PEER_STREAM_STARTED.Stream, (void*)onStreamEvent,
                                   stream);
        break;
    }

    case QUIC_CONNECTION_EVENT_DATAGRAM_RECEIVED: {
        // An unreliable datagram. The buffer is only valid during this callback.
        const QUIC_BUFFER* buf = event->DATAGRAM_RECEIVED.Buffer;
        std::cout << "[server] datagram (" << buf->Length << " bytes): "
                  << std::string((const char*)buf->Buffer, buf->Length) << "\n";
        self->datagrams++;
        break;
    }

    default:
        break;
    }
    return QUIC_STATUS_SUCCESS;
}

QUIC_STATUS QUIC_API QuicServer::onStreamEvent(HQUIC handle, void* context,
                                               QUIC_STREAM_EVENT* event) {
    auto* stream = (Stream*)context;
    QuicServer* self = stream->connection->server;

    switch (event->Type) {
    case QUIC_STREAM_EVENT_RECEIVE: {
        // Received bytes may arrive split over several buffers.
        std::string text;
        for (uint32_t i = 0; i < event->RECEIVE.BufferCount; ++i) {
            const QUIC_BUFFER& b = event->RECEIVE.Buffers[i];
            text.append((const char*)b.Buffer, b.Length);
        }
        // A zero-length receive just carries the FIN ("no more data"); skip it.
        if (text.empty()) break;
        std::cout << "[server] stream data (" << text.size() << " bytes): " << text << "\n";
        self->streamMessages++;
        break;  // returning SUCCESS tells MsQuic we consumed all the bytes
    }

    case QUIC_STREAM_EVENT_PEER_SEND_SHUTDOWN:
        // The client finished sending; finish our (empty) side too so the stream can close.
        MsQuic->StreamShutdown(handle, QUIC_STREAM_SHUTDOWN_FLAG_GRACEFUL, 0);
        break;

    case QUIC_STREAM_EVENT_PEER_SEND_ABORTED:
        MsQuic->StreamShutdown(handle, QUIC_STREAM_SHUTDOWN_FLAG_ABORT, 0);
        break;

    case QUIC_STREAM_EVENT_SHUTDOWN_COMPLETE:
        // Last event for this stream.
        if (!event->SHUTDOWN_COMPLETE.AppCloseInProgress) MsQuic->StreamClose(handle);
        delete stream;
        break;

    default:
        break;
    }
    return QUIC_STATUS_SUCCESS;
}

int runServer(const CertOptions& cert, uint16_t port) {
    QuicLibrary lib;
    if (!lib.open()) return 1;

    QuicServer server;
    if (!server.start(lib.registration(), cert, port)) return 1;

    std::cout << "[server] press Ctrl+C to stop\n";
    installStopHandler();
    while (!stopRequested()) std::this_thread::sleep_for(std::chrono::milliseconds(100));

    std::cout << "[server] stopping\n";
    server.stop();
    lib.close();
    return 0;
}
