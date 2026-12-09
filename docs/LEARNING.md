# QuicKVM — Learning Notes

Plain-English notes on every file and every concept in this project, so each line
can be explained in an interview. This file grows with each build phase.

---

## Part 1 — The files

### Build files

- **`CMakeLists.txt`**: tells CMake what to build. It finds MsQuic (installed by
  vcpkg), turns on warnings, and builds the `quickvm` executable.
- **`CMakePresets.json`**: stores the usual configure command (Ninja generator,
  `build/` folder, vcpkg toolchain file, Release mode), so the whole build is
  `cmake --preset default` + `cmake --build build` on both Windows and macOS.
- **`vcpkg.json`**: the dependency list (`msquic`, `doctest`). vcpkg in "manifest
  mode" reads it during configure and builds those libraries into
  `build/vcpkg_installed`. `builtin-baseline` pins the exact vcpkg commit so every
  machine (and CI) gets the same library versions.

### Scripts

- **`scripts/gen-cert.ps1`** (Windows): makes a self-signed certificate with
  `New-SelfSignedCertificate` in the current user's Windows certificate store
  (`Cert:\CurrentUser\My`, no admin needed). It saves the cert's SHA-1
  **thumbprint** to `certs/server.thumbprint`.
- **`scripts/gen-cert.sh`** (macOS/Linux): makes a self-signed cert with `openssl`
  as PEM files (`certs/cert.pem`, `certs/key.pem`).
- **Why two approaches?** On Windows, vcpkg builds MsQuic on top of **Schannel**
  (the Windows TLS library). We tested it: that build rejects both PEM files and
  PKCS#12 (`.pfx`) blobs with `QUIC_STATUS_NOT_SUPPORTED` (`0x80004002`). Schannel
  works with certificates **in a Windows certificate store**, so the server loads
  the cert by thumbprint (`QUIC_CREDENTIAL_TYPE_CERTIFICATE_HASH_STORE`). On macOS,
  MsQuic uses **OpenSSL (quictls)**, which reads PEM files directly
  (`QUIC_CREDENTIAL_TYPE_CERTIFICATE_FILE`).

### Source

- **`src/quic_common.h/.cpp`**: everything both sides need from MsQuic:
  - `MsQuic`: the API function table returned by `MsQuicOpen2`. It's the only
    global. Every static callback needs it, and it's read-only after startup.
  - `kAlpn`: the ALPN string `"quickvm"`. Client and server must use the same
    one, or the TLS handshake fails.
  - `QuicLibrary`: opens the library and the **Registration**. Closing it shuts
    down the registration, then calls `MsQuicClose`.
  - `openServerConfiguration` / `openClientConfiguration`: a **Configuration**
    holds the ALPN, the settings (idle timeout, datagrams on, 2 peer streams) and the
    TLS credentials. The server loads its cert from the Windows store (by
    thumbprint) or from PEM files on macOS. For now
    the client skips certificate checks (marked `TEST ONLY`). Phase 6 replaces that
    with pinning.
  - `SendBuffer`: MsQuic **does not copy** data you send. The buffer has to stay
    alive until MsQuic is done with it. So each send gets a heap buffer, passed as
    the "client context", and deleted in `SEND_COMPLETE` (streams) or in the final
    `DATAGRAM_SEND_STATE_CHANGED` (datagrams).
  - `installStopHandler` / `stopRequested`: Ctrl+C sets an atomic flag. The main
    thread polls it and shuts down in the right order. A signal handler may not do
    real work (lock mutexes, call MsQuic), so it only sets the flag.
- **`src/server.h/.cpp`**: the QUIC server.
  - `start`: open configuration → `ListenerOpen` → `ListenerStart` on the UDP port.
  - `onListenerEvent` (`NEW_CONNECTION`): gives the new connection a context
    object and our connection callback (`SetCallbackHandler`), then
    `ConnectionSetConfiguration`, which lets the paused TLS handshake continue.
  - `onConnectionEvent`: handles `CONNECTED`, the shutdown events,
    `PEER_STREAM_STARTED` (the client opened a stream, so we attach the stream
    callback) and `DATAGRAM_RECEIVED`.
  - `onStreamEvent`: `RECEIVE` gives us bytes. On `PEER_SEND_SHUTDOWN` we close our
    side too. On `SHUTDOWN_COMPLETE` we `StreamClose`.
  - `stop`: shut down connections and wait for them → close listener → close
    configuration. New connections are refused while stopping.
- **`src/client.h/.cpp`**: the QUIC client.
  - `connect`: `ConnectionOpen` → `ConnectionStart` (non-blocking). It then waits
    on a condition variable until the `CONNECTED` event arrives **and**
    `DATAGRAM_STATE_CHANGED` says the server accepts datagrams. Then it opens and
    starts the "input" stream.
  - `sendStream` / `sendDatagram`: `StreamSend` / `DatagramSend` with a `SendBuffer`.
  - `close`: graceful stream shutdown (a FIN after the queued data, so nothing is
    lost) → wait → connection shutdown → wait for `SHUTDOWN_COMPLETE` →
    `ConnectionClose` → `ConfigurationClose`.
- **`src/main.cpp`**: hand-written argument parsing (no library needed) and the
  modes `server`, `client` and `selftest`. `selftest` runs a server and a client
  in one process over 127.0.0.1. It passes when the server has received both a
  stream message and a datagram.

---

## Part 2 — Concepts

### QUIC
A transport protocol (RFC 9000) that runs over **UDP**. It provides what TCP
provides (reliability, ordering, congestion control) plus:
- **built-in TLS 1.3**, so every QUIC connection is encrypted;
- **several independent streams** in one connection;
- **unreliable datagrams** (RFC 9221) in the same encrypted connection;
- it runs in user space (here, MsQuic is a library inside our process).

### MsQuic's object tree and event-driven callbacks
`Registration → Configuration → Listener / Connection → Stream`. Every object is
an `HQUIC` handle, and children are closed before their parents. Nothing blocks.
Calls like `ConnectionStart` return at once, and MsQuic later calls **our callback**
on one of its worker threads with an event (`CONNECTED`, `RECEIVE`, ...). That's why
the client waits on a condition variable: the callback sets a flag and wakes it.
Rules that follow from this:
- Data handed to a callback (`RECEIVE` buffers, a datagram) is valid **only during
  the callback**. Copy it if you need it later.
- A handle may be closed only after its `SHUTDOWN_COMPLETE` event.
- Per-object state lives in a context struct passed as `void* context`, not in globals.

### TLS and certificates
TLS 1.3 encrypts the connection and lets the client verify the server's identity.
The server proves who it is with a **certificate** (public key + name, signed) and
the matching **private key**. Ours is **self-signed**: no certificate authority
vouches for it, so normal validation would reject it. In Phases 1–4 the client
skips validation. Traffic is still encrypted, but a man-in-the-middle could pose
as the server. Phase 6 adds **certificate pinning**: the client knows the exact
SHA-256 fingerprint of our cert and rejects any other.

(More concepts are added in later phases: streams vs datagrams, head-of-line
blocking, the running-total motion trick, CGEventTap, SendInput.)
