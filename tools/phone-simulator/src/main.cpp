// framebird-phone-sim: a simulated iPhone for developing the desktop app.
//
//   framebird-phone-sim [--name "Desk iPhone"] [--port 47390] [--no-mdns] [--verbose]

#include "platform/mdns_advertiser.h"
#include "phone_server.h"
#include "platform/strings.h"

#include <framebird/protocol/packet.hpp>
#include <framebird/util/log.hpp>

#include <mfapi.h>
#include <objbase.h>

#include <cstdio>
#include <memory>
#include <string>
#include <string_view>

using namespace framebird;

int main(int argc, char** argv) {
    sim::PhoneOptions options;
    bool advertise = true;

    for (int i = 1; i < argc; ++i) {
        const std::string_view arg = argv[i];
        if (arg == "--name" && i + 1 < argc) {
            options.device_name = argv[++i];
        } else if (arg == "--port" && i + 1 < argc) {
            options.port = static_cast<uint16_t>(std::stoi(argv[++i]));
        } else if (arg == "--no-mdns") {
            advertise = false;
        } else if (arg == "--verbose") {
            set_min_log_level(LogLevel::Debug);
        } else {
            std::fprintf(stderr, "usage: framebird-phone-sim [--name NAME] [--port PORT] [--no-mdns] [--verbose]\n");
            return 2;
        }
    }

    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    MFStartup(MF_VERSION, MFSTARTUP_LITE);

    try {
        sim::PhoneServer server(options);

        std::unique_ptr<win::MdnsAdvertiser> advertiser;
        if (advertise) {
            advertiser = std::make_unique<win::MdnsAdvertiser>(
                win::to_wide(options.device_name), win::to_wide(protocol::kBonjourServiceType), options.port);
        }
        server.run();
    } catch (const std::exception& error) {
        log_error("{}", error.what());
        return 1;
    }
}
