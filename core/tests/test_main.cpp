#include "test.hpp"

#include "framebird/util/log.hpp"

#include <cstdio>
#include <exception>

int main() {
    framebird::set_min_log_level(framebird::LogLevel::Warning);

    int failed = 0;
    for (const auto& test : framebird::test::registry()) {
        try {
            test.body();
            std::printf("  pass  %s\n", test.name);
        } catch (const std::exception& error) {
            ++failed;
            std::printf("  FAIL  %s\n        %s\n", test.name, error.what());
        }
    }

    const auto total = framebird::test::registry().size();
    std::printf("\n%zu passed, %d failed\n", total - static_cast<size_t>(failed), failed);
    return failed == 0 ? 0 : 1;
}
