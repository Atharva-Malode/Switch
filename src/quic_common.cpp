// quic_common.cpp - see quic_common.h.
#include "quic_common.h"

#include <atomic>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iostream>

const QUIC_API_TABLE* MsQuic = nullptr;

static const char kAlpnText[] = "quickvm";
const QUIC_BUFFER kAlpn = {sizeof(kAlpnText) - 1, (uint8_t*)kAlpnText};

bool quicOk(QUIC_STATUS status, const char* what) {
    if (QUIC_SUCCEEDED(status)) return true;
    // QUIC_STATUS is an HRESULT on Windows and an errno-style code elsewhere.
    std::cerr << "[quic] " << what << " failed, status 0x" << std::hex
              << (unsigned long)status << std::dec << "\n";
    return false;
}

CertOptions defaultCertOptions() {
    CertOptions c;
#ifdef _WIN32
    std::ifstream f("certs/server.thumbprint");
    f >> c.certHash;  // stays empty if the file doesn't exist
#else
    c.certFile = "certs/cert.pem";
    c.keyFile = "certs/key.pem";
#endif
    return c;
}

bool QuicLibrary::open() {
    // MsQuicOpen2 loads the library and gives us the API function table.
    if (!quicOk(MsQuicOpen2(&MsQuic), "MsQuicOpen2")) return false;
    opened_ = true;

    // A Registration is MsQuic's per-app context: it owns the worker threads.
    // LOW_LATENCY tells MsQuic to favour latency over throughput, which suits input.
    QUIC_REGISTRATION_CONFIG config = {"quickvm", QUIC_EXECUTION_PROFILE_LOW_LATENCY};
    if (!quicOk(MsQuic->RegistrationOpen(&config, &registration_), "RegistrationOpen")) {
        close();
        return false;
    }
    return true;
}

void QuicLibrary::close() {
    if (registration_) {
        // RegistrationClose blocks until every connection under it has closed.
        // Shutdown first so a leftover connection can't make us hang here.
        MsQuic->RegistrationShutdown(registration_, QUIC_CONNECTION_SHUTDOWN_FLAG_NONE, 0);
        MsQuic->RegistrationClose(registration_);
        registration_ = nullptr;
    }
    if (opened_) {
        MsQuicClose(MsQuic);
        MsQuic = nullptr;
        opened_ = false;
    }
}

// Settings shared by both sides.
static QUIC_SETTINGS commonSettings() {
    QUIC_SETTINGS s;
    std::memset(&s, 0, sizeof(s));

    // Close the connection if nothing is heard for 10 s (the client heartbeats every 1 s).
    s.IdleTimeoutMs = 10000;
    s.IsSet.IdleTimeoutMs = TRUE;

    // Allow unreliable datagrams (RFC 9221) in both directions; motion uses them.
    s.DatagramReceiveEnabled = TRUE;
    s.IsSet.DatagramReceiveEnabled = TRUE;

    // Let the peer open up to 2 bidirectional streams: "input" and "bulk".
    s.PeerBidiStreamCount = 2;
    s.IsSet.PeerBidiStreamCount = TRUE;
    return s;
}

#ifdef _WIN32
// "A1B2..." (40 hex chars) -> 20 bytes. Returns false if it isn't valid hex.
static bool parseThumbprint(const std::string& hex, uint8_t out[20]) {
    if (hex.size() != 40) return false;
    for (int i = 0; i < 20; ++i) {
        unsigned value = 0;
        if (std::sscanf(hex.c_str() + 2 * i, "%2x", &value) != 1) return false;
        out[i] = (uint8_t)value;
    }
    return true;
}
#endif

HQUIC openServerConfiguration(HQUIC registration, const CertOptions& cert) {
    QUIC_SETTINGS settings = commonSettings();
    HQUIC configuration = nullptr;
    if (!quicOk(MsQuic->ConfigurationOpen(registration, &kAlpn, 1, &settings, sizeof(settings),
                                          nullptr, &configuration),
                "ConfigurationOpen(server)"))
        return nullptr;

    QUIC_CREDENTIAL_CONFIG cred;
    std::memset(&cred, 0, sizeof(cred));
    cred.Flags = QUIC_CREDENTIAL_FLAG_NONE;

    // These must stay alive until ConfigurationLoadCredential returns (it is synchronous).
#ifdef _WIN32
    // Schannel: look the cert up in the current user's "My" store by thumbprint.
    QUIC_CERTIFICATE_HASH_STORE store;
    std::memset(&store, 0, sizeof(store));
    store.Flags = QUIC_CERTIFICATE_HASH_STORE_FLAG_NONE;  // NONE = current user, not machine
    std::strcpy(store.StoreName, "My");
    if (!parseThumbprint(cert.certHash, store.ShaHash)) {
        std::cerr << "No valid certificate thumbprint. Run scripts\\gen-cert.ps1 first,\n"
                     "or pass --cert-hash <40 hex chars>.\n";
        MsQuic->ConfigurationClose(configuration);
        return nullptr;
    }
    cred.Type = QUIC_CREDENTIAL_TYPE_CERTIFICATE_HASH_STORE;
    cred.CertificateHashStore = &store;
#else
    // OpenSSL: load PEM files directly.
    QUIC_CERTIFICATE_FILE pemFiles;
    pemFiles.CertificateFile = cert.certFile.c_str();
    pemFiles.PrivateKeyFile = cert.keyFile.c_str();
    cred.Type = QUIC_CREDENTIAL_TYPE_CERTIFICATE_FILE;
    cred.CertificateFile = &pemFiles;
#endif

    if (!quicOk(MsQuic->ConfigurationLoadCredential(configuration, &cred),
                "ConfigurationLoadCredential(server certificate)")) {
        MsQuic->ConfigurationClose(configuration);
        return nullptr;
    }
    return configuration;
}

HQUIC openClientConfiguration(HQUIC registration) {
    QUIC_SETTINGS settings = commonSettings();
    HQUIC configuration = nullptr;
    if (!quicOk(MsQuic->ConfigurationOpen(registration, &kAlpn, 1, &settings, sizeof(settings),
                                          nullptr, &configuration),
                "ConfigurationOpen(client)"))
        return nullptr;

    QUIC_CREDENTIAL_CONFIG cred;
    std::memset(&cred, 0, sizeof(cred));
    cred.Type = QUIC_CREDENTIAL_TYPE_NONE;  // the client presents no certificate
    // TEST ONLY: accept any server certificate. The connection is still encrypted,
    // but we don't check WHO we're talking to. Phase 6 replaces this with pinning.
    cred.Flags = QUIC_CREDENTIAL_FLAG_CLIENT | QUIC_CREDENTIAL_FLAG_NO_CERTIFICATE_VALIDATION;

    if (!quicOk(MsQuic->ConfigurationLoadCredential(configuration, &cred),
                "ConfigurationLoadCredential(client)")) {
        MsQuic->ConfigurationClose(configuration);
        return nullptr;
    }
    return configuration;
}

// Signal handlers may only touch lock-free atomics, so this is a global by necessity.
static std::atomic<bool> g_stopRequested{false};

static void onSignal(int) { g_stopRequested = true; }

void installStopHandler() { std::signal(SIGINT, onSignal); }
bool stopRequested() { return g_stopRequested; }

SendBuffer* SendBuffer::make(const void* data, size_t len) {
    auto* b = new SendBuffer;
    b->bytes.assign((const uint8_t*)data, (const uint8_t*)data + len);
    b->quic.Buffer = b->bytes.data();
    b->quic.Length = (uint32_t)b->bytes.size();
    return b;
}
