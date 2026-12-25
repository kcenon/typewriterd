#include <iostream>
#include <string_view>

int main(int argc, char* argv[]) {
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg(argv[i]);
        if (arg == "--version") {
            std::cout << "typewriterctl " << TYPEWRITERD_VERSION << '\n';
            return 0;
        }
        if (arg == "--help" || arg == "-h") {
            std::cout << "typewriterctl " << TYPEWRITERD_VERSION << "\n"
                      << "Usage: typewriterctl [--version] [--help]\n";
            return 0;
        }
    }

    std::cout << "typewriterctl " << TYPEWRITERD_VERSION << " (IPC available in Phase 4)\n";
    return 0;
}
