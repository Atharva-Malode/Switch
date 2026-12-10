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
    thumbprint) or from PEM files on macOS. The client turns off normal CA
    validation and checks the certificate itself (pinning, see Part 2). The client
    also sets `KeepAliveIntervalMs = 1000`, so an idle connection stays up while a
    dead one hits the 5 s idle timeout quickly.
  - `defaultPin`: reads `certs/server.pin`, the client's default pinned fingerprint.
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
  - Each `Connection` owns an `InputSession` (the meaning of the messages) and
    remembers the client's stream so it can **reply** (Leave, Pong).
  - `onConnectionEvent`: handles `CONNECTED`, the shutdown events (each one calls
    `session->disconnected()` so held keys are released at once),
    `PEER_STREAM_STARTED` (attach the stream callback) and `DATAGRAM_RECEIVED`
    (decode one frame, hand it to the session).
  - `onStreamEvent`: `RECEIVE` bytes go into a `StreamDecoder`; every complete
    message goes to the session. A malformed frame or wrong protocol version closes
    the connection with an application error code.
  - `inputMutex_`: one injector is shared by all connections; this serialises it.
  - `runServer`: picks the sink: `WinInjector` on Windows, `LogSink` elsewhere.
  - `stop`: shut down connections and wait for them → close listener → close
    configuration. New connections are refused while stopping.
- **`src/client.h/.cpp`**: the QUIC client.
  - `connect`: `ConnectionOpen` → `ConnectionStart` (non-blocking). It then waits
    on a condition variable until the `CONNECTED` event arrives **and**
    `DATAGRAM_STATE_CHANGED` says the server accepts datagrams. Then it opens and
    starts the "input" stream and sends `Hello`.
  - `PEER_CERTIFICATE_RECEIVED`: hashes the server certificate's DER bytes with
    SHA-256 and compares with the pin. A mismatch returns `QUIC_STATUS_BAD_CERTIFICATE`,
    which aborts the handshake with a TLS alert.
  - `onMessage`: messages from the server (stream or datagram) are passed to this
    callback **without holding any lock**, which avoids a lock-order deadlock with the
    Controller (it holds its lock while sending through the client).
  - `sendStream` / `sendDatagram`: `StreamSend` / `DatagramSend` with a `SendBuffer`.
  - `close`: graceful stream shutdown (a FIN after the queued data, so nothing is
    lost) → wait → connection shutdown → wait for `SHUTDOWN_COMPLETE` →
    `ConnectionClose` → `ConfigurationClose`.
- **`src/protocol.h/.cpp`**: the wire format. Every message is a frame
  `[type][length][payload]`, little-endian. The length lets old code skip unknown
  types. Also `StreamDecoder` (reassembles frames from stream bytes),
  `MotionSender` / `MotionTracker` (the running-total trick, Part 2).
- **`src/session.h/.cpp`**: what the server does with messages: ignore input until
  `Enter` and after `Exit`, apply motion totals, move before clicking, detect the
  edge facing the Mac (then send `Leave`), answer `Ping`, release everything on
  exit or disconnect. No MsQuic and no Windows APIs, so it is unit-tested.
- **`src/controller.h/.cpp`**: the client-side twin: active or not, motion totals,
  Cmd/Ctrl swap, the reliable motion "sync" 30 ms after the mouse stops, and `Leave`
  handling. One mutex, because three threads call it (capture, MsQuic, main).
- **`src/input/input_sink.h`**: the interface the session talks to.
  `fake_sinks.h` has `RecordingSink` (tests, selftest) and `LogSink`.
- **`src/input/inject_win.cpp`**: the Windows sink, with `SendInput`. Moves are
  **absolute** (normalized 0..65535 over the virtual desktop) from a position we
  track ourselves. Keys are sent as **scancodes**, so the PC's keyboard layout
  decides the character, as with a real keyboard. The process is made
  per-monitor DPI aware so coordinates are real pixels on scaled displays.
- **`src/input/capture_mac.cpp`**: the Mac side, with a `CGEventTap` on its own
  thread running a `CFRunLoop`. It handles the hotkey, edge detection, freezing
  the cursor, scroll conversion, modifier keys (`flagsChanged`) and Caps Lock.
- **`src/input/keymap.cpp`**: Mac keycode → USB HID usage → Windows scancode.
- **`src/sha256.cpp`**: SHA-256 for the pin, tested against the FIPS vectors.
- **`src/app.cpp`**: the modes `client` (reconnect loop), `demo` and `selftest`.
  `src/bench/bench.cpp`: `bench`.
- **`src/main.cpp`**: hand-written argument parsing (no library needed).
- **`tests/test_main.cpp`**: doctest unit tests for everything platform-neutral.
- **`scripts/cert-pin.ps1`**: prints and saves the server certificate's pin.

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
vouches for it, so normal validation would reject it. Skipping validation still
encrypts traffic, but then a man-in-the-middle could pose as the server.

### Certificate pinning
Instead of trusting a CA, the client knows the exact **SHA-256 fingerprint** of
our server's certificate (`certs/server.pin`) and rejects anything else. MsQuic is
told `NO_CERTIFICATE_VALIDATION` (no CA check) plus `INDICATE_CERTIFICATE_RECEIVED`
(hand us the certificate) and `USE_PORTABLE_CERTIFICATES` (as raw DER bytes, the
same on Schannel and OpenSSL). An attacker can't produce a certificate with the
same hash without our private key. Without a pin, the client connects but prints
the fingerprint, so you can check it once and save it ("trust on first use").

### Streams vs datagrams, and head-of-line blocking
A QUIC **stream** is reliable and ordered: a lost packet is resent, and the data
**behind it waits** until it arrives (head-of-line blocking). That's right for
clicks and keys: losing a "key up" would leave a key stuck down. A **datagram** is
never resent, and nothing waits for it. That's right for mouse motion: a resent old
position is useless, because a newer one is already on the way.

### The running-total motion trick
The client never sends "moved by (dx, dy)". It sends "total movement so far is
(X, Y)", with a sequence number. The server applies `total - lastTotal`. So:
- a **lost** datagram costs nothing, because the next one includes its movement;
- a **late** one has an older sequence number and is ignored;
- a **click** (on the stream) carries the totals too, so the server moves the
  cursor to the right place before clicking, whatever happened to the datagrams;
- 30 ms after the mouse stops, the client sends the totals once more on the stream,
  so a lost **last** datagram can't leave the cursor a few pixels short.
Sequence numbers and totals are 32-bit and allowed to wrap. Differences are taken
with unsigned arithmetic (exact modulo 2^32), and "newer" means
`(int32_t)(seq - last) > 0`, the same trick TCP uses for its sequence numbers.

### CGEventTap (macOS capture)
An event tap is a callback that sees input events **before applications do**.
Ours is at the HID level (`kCGHIDEventTap`) and is an active filter, so returning
`NULL` **swallows** the event. While the PC is in control, everything is forwarded
and swallowed, and `CGAssociateMouseAndMouseCursorPosition(false)` freezes the Mac
pointer. The mouse still reports deltas, but the pointer doesn't move. macOS
requires the **Accessibility** permission for this, and switches a tap off if its
callback is too slow (`kCGEventTapDisabledByTimeout`), so we switch it back on.
Modifier keys don't produce key-down/up events, only `flagsChanged`. Left and right
are told apart with the device-dependent flag bits.

### SendInput (Windows injection)
`SendInput` puts events in the same input queue as real hardware. We send
**absolute** moves so Windows' pointer acceleration isn't applied on top of the
Mac's, and **scancodes** (the physical key) rather than characters. Windows limits:
a normal process can't inject into an elevated window (UIPI), and the secure
desktop (lock screen, Ctrl+Alt+Del, UAC) never accepts injected input.

### Switching screens and safety
Control moves to the PC when the Mac pointer is pushed against the edge facing it
(the server is told where along the edge to place its cursor), or with
Ctrl+Option+K. It returns when the PC cursor is pushed against the edge facing the
Mac (the server sends `Leave`), but not during a drag. Whenever control leaves or
the connection drops, the server **releases every key and button it pressed**, and
the Mac capture unfreezes the pointer. Nothing can stay stuck.

### Key codes
Each OS has its own key numbering. On the wire we use **USB HID usage codes**,
which is what a USB keyboard itself sends. It's neutral, so each side maps only to
and from its own codes.
