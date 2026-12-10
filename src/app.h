// app.h - the program's modes (everything main.cpp can run besides `server`).
#pragma once

#include "controller.h"
#include "quic_common.h"

#include <cstdint>
#include <string>

struct AppOptions {
    std::string mode;
    std::string host;
    uint16_t port = 4567;
    CertOptions cert = defaultCertOptions();  // server side
    std::string pin = defaultPin();           // client side: expected server fingerprint
    ControllerOptions controller;
    int count = 500;                          // bench: pings per channel
};

// `quickvm client <ip>`: capture the Mac's keyboard and mouse and control the PC.
// Reconnects by itself if the connection drops. macOS only.
int runClient(const AppOptions& opt);

// `quickvm demo <ip>`: no capture; moves the server's cursor in a circle. Works
// on any platform, so the whole path can be tested without the Mac permissions.
int runDemo(const AppOptions& opt);

// `quickvm bench <ip>`: round-trip latency of the reliable stream vs datagrams.
int runBench(const AppOptions& opt);

// `quickvm selftest`: server + client in one process over 127.0.0.1, with a fake
// input sink. Checks the protocol, the motion totals and certificate pinning.
int runSelfTest(const AppOptions& opt);
