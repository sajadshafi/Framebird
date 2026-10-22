#pragma once

// A deliberately tiny test harness so the core builds with no third-party dependencies.

#include <format>
#include <functional>
#include <stdexcept>
#include <string>
#include <vector>

namespace framebird::test {

struct TestCase {
    const char* name;
    std::function<void()> body;
};

inline std::vector<TestCase>& registry() {
    static std::vector<TestCase> tests;
    return tests;
}

struct Registrar {
    Registrar(const char* name, std::function<void()> body) { registry().push_back({name, std::move(body)}); }
};

class Failure : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

} // namespace framebird::test

#define FB_CONCAT_INNER(a, b) a##b
#define FB_CONCAT(a, b) FB_CONCAT_INNER(a, b)

#define TEST_CASE(name)                                                                                     \
    static void FB_CONCAT(test_body_, __LINE__)();                                                          \
    static const ::framebird::test::Registrar FB_CONCAT(test_registrar_, __LINE__)(                          \
        name, FB_CONCAT(test_body_, __LINE__));                                                             \
    static void FB_CONCAT(test_body_, __LINE__)()

#define CHECK(expr)                                                                                         \
    do {                                                                                                    \
        if (!(expr)) {                                                                                      \
            throw ::framebird::test::Failure(std::format("{}:{}: CHECK({}) failed", __FILE__, __LINE__, #expr)); \
        }                                                                                                   \
    } while (false)

#define CHECK_THROWS(expr)                                                                                  \
    do {                                                                                                    \
        bool threw = false;                                                                                 \
        try {                                                                                               \
            (void)(expr);                                                                                   \
        } catch (...) {                                                                                     \
            threw = true;                                                                                   \
        }                                                                                                   \
        if (!threw) {                                                                                       \
            throw ::framebird::test::Failure(                                                               \
                std::format("{}:{}: CHECK_THROWS({}) did not throw", __FILE__, __LINE__, #expr));           \
        }                                                                                                   \
    } while (false)
