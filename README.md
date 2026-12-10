# QuicKVM

Use a Mac's keyboard and mouse to control a Windows PC over the local network,
like a software KVM switch. Input goes over **QUIC** (MsQuic): mouse motion as
unreliable datagrams, clicks and keys on a reliable stream, all encrypted with
TLS 1.3 and protected by certificate pinning.

```
 Mac (client)                                     Windows PC (server)
 CGEventTap  -> Controller -> QUIC  ==== Wi-Fi ===> QUIC -> InputSession -> SendInput
 (capture)      (on/off, totals)   datagrams+stream        (totals, edges)   (inject)
```

## Build

Both machines: install CMake, Ninja and vcpkg (`VCPKG_ROOT` set), then:

```sh
cmake --preset default      # first time only (vcpkg builds MsQuic)
cmake --build build
```

On Windows, run these in the **x64 Native Tools Command Prompt for VS**.

## First-time setup

**Windows (server):**
```powershell
powershell -ExecutionPolicy Bypass -File scripts\gen-cert.ps1   # once: makes the TLS cert
powershell -ExecutionPolicy Bypass -File scripts\cert-pin.ps1   # prints the pin to give the Mac
```

**Mac (client):** save that pin so the Mac only accepts *your* PC:
```sh
mkdir -p certs && echo <PIN> > certs/server.pin
```
Then give your terminal app the **Accessibility** permission: System Settings >
Privacy & Security > Accessibility. quickvm asks for it the first time; after
turning it on, quit and reopen the terminal.

## Run

```powershell
# Windows
build\quickvm.exe server
```
```sh
# Mac
./build/quickvm client <PC-IP> --speed 2
```

- Push the pointer off the **right edge** of the Mac's screen to control the PC,
  and push it off the PC's **left edge** to come back. `--edge left|top|bottom|none`
  changes the side.
- **Ctrl+Option+K** always switches, in both directions.
- `--swap-cmd-ctrl`: Cmd+C / Cmd+V copy and paste on the PC.
- `--speed X`: pointer speed on the PC. Retina Macs report movement in points,
  so `2` usually feels right.
- While you control the PC, Ctrl+C goes to the PC. Switch back first to quit.
- If the connection drops, control returns to the Mac and the client reconnects.
  The PC releases every held key and button.

## Test

```sh
build/quickvm_tests              # unit tests: protocol, motion totals, session, keymaps, SHA-256
build/quickvm selftest           # server + client over 127.0.0.1, including pinning
build/quickvm demo <PC-IP>       # moves the PC's cursor in a circle (no Mac permissions needed)
build/quickvm bench <PC-IP>      # round-trip latency: stream vs datagram
```

## Limits (set by Windows and macOS)

- Windows doesn't let a normal process type into **admin windows** (Task Manager,
  installers). Run the server as administrator if you need that.
- The lock screen, Ctrl+Alt+Del and UAC prompts never accept injected input.
- The Mac's top-row media keys (brightness, volume) are special events and are
  not forwarded.

See [docs/LEARNING.md](docs/LEARNING.md) for how every part works.
