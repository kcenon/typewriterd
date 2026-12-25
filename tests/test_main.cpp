#include "test_framework.hpp"

#include <exception>
#include <iostream>

int main() {
    const auto& cases = typewriter::test::registry();
    int failed = 0;

    for (const auto& tc : cases) {
        try {
            tc.fn();
            std::cout << "[PASS] " << tc.name << '\n';
        } catch (const std::exception& ex) {
            std::cerr << "[FAIL] " << tc.name << " -> " << ex.what() << '\n';
            ++failed;
        }
    }

    std::cout << (cases.size() - static_cast<size_t>(failed)) << "/" << cases.size()
              << " tests passed.\n";
    return failed == 0 ? 0 : 1;
}
