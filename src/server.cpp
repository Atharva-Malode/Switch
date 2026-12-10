// server.cpp - QUIC server. MsQuic is event-driven: we never "read" from a socket.
// Instead MsQuic calls our callbacks on its own worker threads when something happens.
#include "server.h"

#include "protocol.h"
#include "session.h"

#ifdef _WIN32
#include "input/inject_win.h"
#else
#include "input/fake_sinks.h"
#endif

#include <chrono>
#include <cstring>
#include <iostream>
#include <memory>
#include <string>
#include <thread>
#include <vector>

// Application error code sent when we close a connection for a protocol error.
static constexpr QUIC_UINT62 kProtocolError = 1;

// One accepted client connection.
struct QuicServer::Connection {
    QuicServer* server = nullptr;
    HQUIC handle = nullptr;
    std::unique_ptr<InputSession> session;

    // The client's input stream, used for replies (Leave, Pong). Cleared when the
    // stream shuts down; the mutex stops a reply racing with that.
    std::mutex sendMutex;
    HQUIC replyStream = nullptr;

    void reply(const proto::Message& m, bool unreliable);
};

// One stream the client opened on a connection.
struct QuicServer::Stream {
    Connection* connection;
    proto::StreamDecoder decoder;
};

void QuicServer::Connection::reply(const proto::Message& m, bool unreliable) {
    const std::vector<uint8_t> bytes = proto::encode(m);
    SendBuffer* buf = SendBuffer::make(bytes.data(), bytes.size());
    QUIC_STATUS status;
    if (unreliable) {
        status = MsQuic->DatagramSend(handle, &buf->quic, 1, QUIC_SEND_FLAG_NONE, buf);
    } else {
        std::lock_guard<std::mutex> lock(sendMutex);
        status = replyStream
                     ? MsQuic->StreamSend(replyStream, &buf->quic, 1, QUIC_SEND_FLAG_NONE, buf)
                     : QUIC_STATUS_INVALID_STATE;
    }
    if (QUIC_FAILED(status)) delete buf;  // MsQuic never took it
}

bool QuicServer::start(HQUIC registration, const CertOptions& cert, uint16_t port,
                       InputSink& sink) {
    sink_ = &sink;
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
    QUIC_STATUS status = MsQuic->ListenerStart(listener_, &kAlpn, 1, &address);
    if (!quicOk(status, "ListenerStart")) {
        if (status == QUIC_STATUS_ADDRESS_IN_USE)
            std::cerr << "[server] port " << port
                      << " is already in use: is another quickvm server running?\n";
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
    auto* conn = new Connection();
    conn->server = self;
    conn->handle = handle;
    conn->session = std::make_unique<InputSession>(
        *self->sink_, [conn](const proto::Message& m, bool unreliable) { conn->reply(m, unreliable); });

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

    case QUIC_CONNECTION_EVENT_SHUTDOWN_INITIATED_BY_TRANSPORT: {
        // The transport closed it: idle timeout, handshake failure, network error...
        const QUIC_STATUS status = event->SHUTDOWN_INITIATED_BY_TRANSPORT.Status;
        if (status == QUIC_STATUS_CONNECTION_IDLE)
            std::cout << "[server] client went silent (idle timeout), dropping it\n";
        else
            std::cout << "[server] connection closed by transport, status 0x" << std::hex
                      << (unsigned long)status << std::dec << "\n";
        std::lock_guard<std::mutex> lock(self->inputMutex_);
        conn->session->disconnected();  // release held keys as early as possible
        break;
    }

    case QUIC_CONNECTION_EVENT_SHUTDOWN_INITIATED_BY_PEER: {
        std::cout << "[server] client closed the connection\n";
        std::lock_guard<std::mutex> lock(self->inputMutex_);
        conn->session->disconnected();
        break;
    }

    case QUIC_CONNECTION_EVENT_SHUTDOWN_COMPLETE:
        // Last event for this connection: now it is safe to close the handle.
        {
            std::lock_guard<std::mutex> lock(self->inputMutex_);
            conn->session->disconnected();
        }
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
        HQUIC streamHandle = event->PEER_STREAM_STARTED.Stream;
        auto* stream = new Stream{conn, {}};
        MsQuic->SetCallbackHandler(streamHandle, (void*)onStreamEvent, stream);
        std::lock_guard<std::mutex> lock(conn->sendMutex);
        if (!conn->replyStream) conn->replyStream = streamHandle;
        break;
    }

    case QUIC_CONNECTION_EVENT_DATAGRAM_RECEIVED: {
        // An unreliable datagram: exactly one frame. The buffer is only valid
        // during this callback, and decodeFrame copies what it needs.
        const QUIC_BUFFER* buf = event->DATAGRAM_RECEIVED.Buffer;
        self->datagrams++;
        proto::Message m;
        // A broken datagram is just dropped: it may be lost anyway, so it can't matter.
        if (proto::decodeFrame(buf->Buffer, buf->Length, m) == proto::DecodeResult::Ok) {
            std::lock_guard<std::mutex> lock(self->inputMutex_);
            if (!conn->session->handle(m, true))
                MsQuic->ConnectionShutdown(handle, QUIC_CONNECTION_SHUTDOWN_FLAG_NONE, kProtocolError);
        }
        break;
    }

    case QUIC_CONNECTION_EVENT_DATAGRAM_SEND_STATE_CHANGED:
        // Our datagram replies (Pong): free the buffer once MsQuic is done with it.
        if (QUIC_DATAGRAM_SEND_STATE_IS_FINAL(event->DATAGRAM_SEND_STATE_CHANGED.State))
            delete (SendBuffer*)event->DATAGRAM_SEND_STATE_CHANGED.ClientContext;
        break;

    default:
        break;
    }
    return QUIC_STATUS_SUCCESS;
}

QUIC_STATUS QUIC_API QuicServer::onStreamEvent(HQUIC handle, void* context,
                                               QUIC_STREAM_EVENT* event) {
    auto* stream = (Stream*)context;
    Connection* conn = stream->connection;
    QuicServer* self = conn->server;

    switch (event->Type) {
    case QUIC_STREAM_EVENT_RECEIVE: {
        // Received bytes may arrive split over several buffers, and frames may be
        // split across receives: the decoder reassembles them.
        for (uint32_t i = 0; i < event->RECEIVE.BufferCount; ++i)
            stream->decoder.feed(event->RECEIVE.Buffers[i].Buffer, event->RECEIVE.Buffers[i].Length);
        proto::Message m;
        bool ok = true;
        {
            std::lock_guard<std::mutex> lock(self->inputMutex_);
            while (ok && stream->decoder.next(m)) {
                self->streamMessages++;
                ok = conn->session->handle(m, false);
            }
        }
        if (!ok || stream->decoder.failed()) {
            std::cerr << "[server] protocol error from client, closing the connection\n";
            MsQuic->ConnectionShutdown(conn->handle, QUIC_CONNECTION_SHUTDOWN_FLAG_NONE,
                                       kProtocolError);
        }
        break;  // returning SUCCESS tells MsQuic we consumed all the bytes
    }

    case QUIC_STREAM_EVENT_SEND_COMPLETE:
        delete (SendBuffer*)event->SEND_COMPLETE.ClientContext;
        break;

    case QUIC_STREAM_EVENT_PEER_SEND_SHUTDOWN:
        // The client finished sending; finish our side too so the stream can close.
        MsQuic->StreamShutdown(handle, QUIC_STREAM_SHUTDOWN_FLAG_GRACEFUL, 0);
        break;

    case QUIC_STREAM_EVENT_PEER_SEND_ABORTED:
        MsQuic->StreamShutdown(handle, QUIC_STREAM_SHUTDOWN_FLAG_ABORT, 0);
        break;

    case QUIC_STREAM_EVENT_SHUTDOWN_COMPLETE:
        // Last event for this stream.
        {
            std::lock_guard<std::mutex> lock(conn->sendMutex);
            if (conn->replyStream == handle) conn->replyStream = nullptr;
        }
        if (!event->SHUTDOWN_COMPLETE.AppCloseInProgress) MsQuic->StreamClose(handle);
        delete stream;
        break;

    default:
        break;
    }
    return QUIC_STATUS_SUCCESS;
}

int runServer(const CertOptions& cert, uint16_t port) {
#ifdef _WIN32
    WinInjector sink;
#else
    LogSink sink;  // no injector on this platform: just print what arrives
    std::cout << "[server] note: input injection is only implemented on Windows; logging only\n";
#endif
    QuicLibrary lib;
    if (!lib.open()) return 1;

    QuicServer server;
    if (!server.start(lib.registration(), cert, port, sink)) return 1;

    std::cout << "[server] waiting for the Mac: run  quickvm client <this PC's IP>  there\n"
              << "[server] press Ctrl+C to stop\n";
    installStopHandler();
    while (!stopRequested()) std::this_thread::sleep_for(std::chrono::milliseconds(100));

    std::cout << "[server] stopping\n";
    server.stop();
    lib.close();
    return 0;
}
