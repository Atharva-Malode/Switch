// quic_common.h - MsQuic setup shared by the server, the client and the benchmark.
//
// MsQuic objects form a tree:  Registration -> Configuration -> Listener/Connection -> Stream.
// Every object is a HQUIC handle, and children must be closed before their parent.
#pragma once

#include <msquic.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

// MsQuic hands us a table of function pointers (MsQuic->ConnectionOpen, ...).
// It is set once by QuicLibrary::open() and only read after that. MsQuic's own
// samples use one global for it too, because every static callback needs it.
extern const QUIC_API_TABLE* MsQuic;

// ALPN ("application protocol name") sent in the TLS handshake. Client and server
// must agree on it or the handshake fails, so a random QUIC client can't talk to us.
extern const QUIC_BUFFER kAlpn;

// Prints "<what> failed: 0x..." if status is a failure. Returns true on success.
bool quicOk(QUIC_STATUS status, const char* what);

// Where the server's TLS certificate comes from.
//  - Windows (Schannel build of MsQuic): a cert in the user's Windows certificate
//    store, found by its SHA-1 thumbprint (40 hex chars). Schannel can't load files.
//  - macOS/Linux (OpenSSL build): PEM certificate + PEM private key files.
struct CertOptions {
    std::string certHash;  // Windows: thumbprint, hex
    std::string certFile;  // macOS/Linux: PEM certificate
    std::string keyFile;   // macOS/Linux: PEM private key
};

// Defaults created by scripts/gen-cert.*: on Windows the thumbprint saved in
// certs/server.thumbprint, elsewhere certs/cert.pem + certs/key.pem.
CertOptions defaultCertOptions();

// The client's default pinned fingerprint: the contents of certs/server.pin, or "".
std::string defaultPin();

// Owns the MsQuic library handle and the one Registration this process uses.
class QuicLibrary {
public:
    QuicLibrary() = default;
    ~QuicLibrary() { close(); }
    QuicLibrary(const QuicLibrary&) = delete;
    QuicLibrary& operator=(const QuicLibrary&) = delete;

    bool open();   // MsQuicOpen2 + RegistrationOpen
    void close();  // RegistrationClose + MsQuicClose (safe to call twice)
    HQUIC registration() const { return registration_; }

private:
    HQUIC registration_ = nullptr;
    bool opened_ = false;
};

// A Configuration = ALPN + settings + TLS credentials. Returns nullptr on failure.
HQUIC openServerConfiguration(HQUIC registration, const CertOptions& cert);
HQUIC openClientConfiguration(HQUIC registration);

// Ctrl+C handling for the long-running modes: the handler only sets a flag,
// and the main thread polls stopRequested() and shuts down in the right order.
void installStopHandler();
bool stopRequested();

// MsQuic does not copy the bytes we send: the buffer must stay alive until MsQuic
// tells us it is finished with it (SEND_COMPLETE for streams, a final
// DATAGRAM_SEND_STATE_CHANGED for datagrams). So each send gets its own heap
// buffer, passed as the "client context", and deleted in that event.
struct SendBuffer {
    QUIC_BUFFER quic{};
    std::vector<uint8_t> bytes;

    static SendBuffer* make(const void* data, size_t len);
};
