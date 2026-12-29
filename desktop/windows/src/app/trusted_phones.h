#pragma once

#include <framebird/session/pairing.hpp>

#include <mutex>
#include <string>
#include <vector>

namespace framebird::app {

struct TrustedPhone {
    pairing::Fingerprint fingerprint{};
    std::string name;
};

// The phones the user paired with this computer, kept in
// HKCU\Software\BirdsCode\Framebird\Phones (fingerprint → name). Safe from any thread.
class TrustedPhones {
public:
    [[nodiscard]] bool contains(const pairing::Fingerprint& phone) const;
    [[nodiscard]] std::vector<TrustedPhone> list() const;
    // Throws std::runtime_error if it can't be saved.
    void add(const pairing::Fingerprint& phone, const std::string& name);
    void remove(const pairing::Fingerprint& phone);

private:
    mutable std::mutex mutex_;
};

} // namespace framebird::app
