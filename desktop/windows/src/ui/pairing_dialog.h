#pragma once

#include <framebird/session/receiver.hpp>

#include <memory>
#include <string>

namespace framebird::ui {

// Asks whether the code shown matches the phone's. The dialog runs on a thread of
// its own, so the window and any running video carry on; destroying the prompt closes it.
std::unique_ptr<PairingPrompt> show_pairing_dialog(const std::string& phone_name, const std::string& code);

} // namespace framebird::ui
