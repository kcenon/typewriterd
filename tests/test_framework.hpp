#pragma once

#include <functional>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace typewriter::test {

struct TestCase {
    std::string name;
    std::function<void()> fn;
};

inline std::vector<TestCase>& registry() {
    static std::vector<TestCase> cases;
    return cases;
}

struct Registrar {
    Registrar(std::string name, std::function<void()> fn) {
        registry().push_back(TestCase{std::move(name), std::move(fn)});
    }
};

class AssertionFailure : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

inline void require_true(bool cond, const char* expr, const char* file, int line) {
    if (!cond) {
        std::ostringstream os;
        os << file << ":" << line << ": assertion failed: " << expr;
        throw AssertionFailure(os.str());
    }
}

}  // namespace typewriter::test

#define TW_CONCAT_INNER(a, b) a##b
#define TW_CONCAT(a, b) TW_CONCAT_INNER(a, b)

#define TEST_CASE(name)                                                       \
    static void TW_CONCAT(tw_test_fn_, __LINE__)();                           \
    static ::typewriter::test::Registrar TW_CONCAT(tw_test_reg_, __LINE__)(   \
        (name), TW_CONCAT(tw_test_fn_, __LINE__));                            \
    static void TW_CONCAT(tw_test_fn_, __LINE__)()

#define REQUIRE(expr) \
    ::typewriter::test::require_true(static_cast<bool>(expr), #expr, __FILE__, __LINE__)
