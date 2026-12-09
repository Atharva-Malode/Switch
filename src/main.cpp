// main.cpp - command-line entry point. Parses the mode and options and calls the
// matching runner. All the real work lives in server.cpp / client.cpp.
#include "client.h"
#include "quic_common.h"
#include "server.h"

#include <chrono>
#include <cstdlib>
#include <iostream>
#include <string>
#include <thread>

static void printUsage() {
    std::cout <<
        "QuicKVM - control a Windows PC from a Mac over QUIC\n"
        "\n"
        "Usage:\n"
        "  quickvm server [--port N] [--cert-hash HEX | --cert FILE --key FILE]\n"
        "  quickvm client <server-ip> [--port N]\n"
        "  quickvm selftest [cert options]   (server + client in one process, 127.0.0.1)\n"
        "\n"
        "Default port 4567. Default cert: the thumbprint in certs/server.thumbprint\n"
        "(Windows) or certs/cert.pem + certs/key.pem (macOS). See scripts/gen-cert.*\n";
}

// Options shared by all modes. Kept as a plain struct: no CLI library needed.
struct Options {
    std::string mode;
    std::string host;
    uint16_t port = 4567;
    CertOptions cert = defaultCertOptions();
};

// Returns false (after printing why) if the arguments don't make sense.
static bool parseArgs(int argc, char* argv[], Options& opt) {
    if (argc < 2) return false;
    opt.mode = argv[1];
    for (int i = 2; i < argc; ++i) {
        std::string arg = argv[i];
        bool hasValue = i + 1 < argc;
        if (arg == "--port" && hasValue) {
            opt.port = (uint16_t)std::atoi(argv[++i]);
        } else if (arg == "--cert-hash" && hasValue) {
            opt.cert.certHash = argv[++i];
        } else if (arg == "--cert" && hasValue) {
            opt.cert.certFile = argv[++i];
        } else if (arg == "--key" && hasValue) {
            opt.cert.keyFile = argv[++i];
        } else if (arg[0] != '-' && opt.host.empty()) {
            opt.host = arg;
        } else {
            std::cerr << "Unknown or incomplete option: " << arg << "\n";
            return false;
        }
    }
    if (opt.mode == "client" && opt.host.empty()) {
        std::cerr << "client needs the server's IP address\n";
        return false;
    }
    return true;
}

// Server and client in one process over loopback, so Phase 1 can be checked
// on a single machine. Passes when the server got both the stream message and
// the datagram.
static int runSelfTest(const Options& opt) {
    QuicLibrary lib;
    if (!lib.open()) return 1;

    QuicServer server;
    if (!server.start(lib.registration(), opt.cert, opt.port)) return 1;

    bool passed = false;
    {
        QuicClient client;
        if (client.connect(lib.registration(), "127.0.0.1", opt.port)) {
            const std::string text = "selftest stream message";
            const std::string dgram = "selftest datagram";
            client.sendStream(text.data(), text.size());
            client.sendDatagram(dgram.data(), dgram.size());

            // Wait up to 5 s for the server to report both.
            auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
            while (std::chrono::steady_clock::now() < deadline) {
                if (server.streamMessages > 0 && server.datagrams > 0) {
                    passed = true;
                    break;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
        }
        client.close();
    }
    server.stop();
    lib.close();

    std::cout << (passed ? "SELFTEST PASSED" : "SELFTEST FAILED") << "\n";
    return passed ? 0 : 1;
}

int main(int argc, char* argv[]) {
    Options opt;
    if (!parseArgs(argc, argv, opt)) {
        printUsage();
        return 1;
    }
    if (opt.mode == "server") return runServer(opt.cert, opt.port);
    if (opt.mode == "client") return runClient(opt.host, opt.port);
    if (opt.mode == "selftest") return runSelfTest(opt);

    printUsage();
    return 1;
}
