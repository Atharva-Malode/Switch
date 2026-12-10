// main.cpp - command-line entry point. Parses the mode and options and calls the
// matching runner. The real work lives in server.cpp and app.cpp.
#include "app.h"
#include "server.h"

#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <string>

static void printUsage() {
    std::cout <<
        "QuicKVM - control a Windows PC with a Mac's keyboard and mouse, over QUIC\n"
        "\n"
        "Usage:\n"
        "  quickvm server [--port N] [--cert-hash HEX | --cert FILE --key FILE]\n"
        "  quickvm client <server-ip> [--port N] [--pin SHA256] [--edge right|left|top|bottom|none]\n"
        "                 [--speed X] [--swap-cmd-ctrl]          (macOS)\n"
        "  quickvm demo   <server-ip> [--port N] [--pin SHA256]  (moves the PC's cursor in a circle)\n"
        "  quickvm bench  <server-ip> [--port N] [--pin SHA256] [--count N]\n"
        "  quickvm selftest [cert options]   (server + client in one process, 127.0.0.1)\n"
        "\n"
        "client options:\n"
        "  --edge E          which side of the Mac the PC sits on (default right). Push the\n"
        "                    pointer off that edge to control the PC; push back to return.\n"
        "                    Ctrl+Option+K always switches. 'none' = hotkey only.\n"
        "  --speed X         pointer speed on the PC (default 1.0; try 2 on a Retina Mac)\n"
        "  --swap-cmd-ctrl   Cmd acts as Ctrl on the PC (Cmd+C copies), Ctrl as the Win key\n"
        "  --pin SHA256      the server certificate's fingerprint. Default: certs/server.pin\n"
        "\n"
        "Default port 4567. Default server cert: the thumbprint in certs/server.thumbprint\n"
        "(Windows) or certs/cert.pem + certs/key.pem (macOS). See scripts/gen-cert.*\n";
}

static bool parseEdge(const std::string& s, proto::Edge& out) {
    if (s == "right") out = proto::Edge::Right;
    else if (s == "left") out = proto::Edge::Left;
    else if (s == "top") out = proto::Edge::Top;
    else if (s == "bottom") out = proto::Edge::Bottom;
    else if (s == "none") out = proto::Edge::None;
    else return false;
    return true;
}

// Returns false (after printing why) if the arguments don't make sense.
static bool parseArgs(int argc, char* argv[], AppOptions& opt) {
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
        } else if (arg == "--pin" && hasValue) {
            opt.pin = argv[++i];
        } else if (arg == "--speed" && hasValue) {
            opt.controller.speed = std::atof(argv[++i]);
            if (opt.controller.speed <= 0) {
                std::cerr << "--speed must be positive\n";
                return false;
            }
        } else if (arg == "--edge" && hasValue) {
            if (!parseEdge(argv[++i], opt.controller.windowsSide)) {
                std::cerr << "--edge must be right, left, top, bottom or none\n";
                return false;
            }
        } else if (arg == "--swap-cmd-ctrl") {
            opt.controller.swapCmdCtrl = true;
        } else if (arg == "--count" && hasValue) {
            opt.count = std::max(1, std::atoi(argv[++i]));
        } else if (arg[0] != '-' && opt.host.empty()) {
            opt.host = arg;
        } else {
            std::cerr << "Unknown or incomplete option: " << arg << "\n";
            return false;
        }
    }
    const bool needsHost = opt.mode == "client" || opt.mode == "demo" || opt.mode == "bench";
    if (needsHost && opt.host.empty()) {
        std::cerr << opt.mode << " needs the server's IP address\n";
        return false;
    }
    return true;
}

int main(int argc, char* argv[]) {
    // Flush every log line, even when output goes to a pipe or a file.
    std::cout.setf(std::ios::unitbuf);

    AppOptions opt;
    if (!parseArgs(argc, argv, opt)) {
        printUsage();
        return 1;
    }
    if (opt.mode == "server") return runServer(opt.cert, opt.port);
    if (opt.mode == "client") return runClient(opt);
    if (opt.mode == "demo") return runDemo(opt);
    if (opt.mode == "bench") return runBench(opt);
    if (opt.mode == "selftest") return runSelfTest(opt);

    printUsage();
    return 1;
}
