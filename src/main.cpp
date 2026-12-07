#include <iostream>
#include <string>

int main(int argc, char* argv[]) {
    if (argc < 2) {
        std::cerr << "Usage: " << argv[0] << " <server|client>\n";
        return 1;
    }

    std::string mode = argv[1];
    if (mode == "server") {
        std::cout << "Starting server...\n";
    } else if (mode == "client") {
        std::cout << "Starting client...\n";
    } else {
        std::cerr << "Unknown mode: " << mode << "\n";
        return 1;
    }

    return 0;
}
