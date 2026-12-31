#include "framebird/net/usbmux.hpp"

#include "framebird/util/plist.hpp"

#include <array>
#include <chrono>
#include <format>

namespace framebird::usbmux {
namespace {

using namespace std::chrono_literals;

// usbmuxd packets: a 16-byte little-endian header followed by an XML plist.
constexpr uint32_t kProtocolVersion = 1;
constexpr uint32_t kMessagePlist = 8;
constexpr size_t kHeaderSize = 16;
constexpr uint32_t kMaxPacketSize = 1 << 20;
constexpr const char* kProgramName = "Framebird";

void put_le32(uint8_t* out, uint32_t value) {
    for (int i = 0; i < 4; ++i) {
        out[i] = static_cast<uint8_t>(value >> (8 * i));
    }
}

uint32_t get_le32(const uint8_t* in) {
    return static_cast<uint32_t>(in[0]) | (static_cast<uint32_t>(in[1]) << 8) |
           (static_cast<uint32_t>(in[2]) << 16) | (static_cast<uint32_t>(in[3]) << 24);
}

net::Socket open_service() {
#if defined(_WIN32)
    return net::Socket::connect_tcp("127.0.0.1", 27015, 1000ms);
#else
    return net::Socket::connect_unix("/var/run/usbmuxd");
#endif
}

void send_request(net::Socket& socket, plist::Dict request, uint32_t tag) {
    request.insert_or_assign("ProgName", kProgramName);
    request.insert_or_assign("ClientVersionString", "framebird-1");
    const std::string body = plist::to_xml(request);

    std::vector<uint8_t> packet(kHeaderSize + body.size());
    put_le32(&packet[0], static_cast<uint32_t>(packet.size()));
    put_le32(&packet[4], kProtocolVersion);
    put_le32(&packet[8], kMessagePlist);
    put_le32(&packet[12], tag);
    std::copy(body.begin(), body.end(), packet.begin() + kHeaderSize);
    socket.write_all(packet);
}

plist::Dict receive_response(net::Socket& socket) {
    std::array<uint8_t, kHeaderSize> header{};
    socket.read_exact(header);
    const uint32_t length = get_le32(&header[0]);
    if (length < kHeaderSize || length > kMaxPacketSize) {
        throw net::NetError("invalid usbmuxd response");
    }

    std::vector<uint8_t> body(length - kHeaderSize);
    socket.read_exact(body);
    const auto value = plist::parse_xml({reinterpret_cast<const char*>(body.data()), body.size()});
    const auto* dict = value ? value->as_dict() : nullptr;
    if (!dict) {
        throw net::NetError("malformed usbmuxd response");
    }
    return *dict;
}

} // namespace

bool service_available() {
    try {
        open_service();
        return true;
    } catch (const net::NetError&) {
        return false;
    }
}

std::vector<UsbDevice> list_devices() {
    net::Socket socket = open_service();
    send_request(socket, {{"MessageType", "ListDevices"}}, 1);
    const plist::Dict response = receive_response(socket);

    std::vector<UsbDevice> devices;
    const auto* list = plist::find_array(response, "DeviceList");
    if (!list) {
        return devices;
    }
    for (const auto& entry : *list) {
        const auto* item = entry.as_dict();
        const auto* properties = item ? plist::find_dict(*item, "Properties") : nullptr;
        if (!properties) {
            continue;
        }
        // usbmuxd also lists Wi-Fi-synced devices; those are discovered over Bonjour instead.
        const auto* connection = plist::find_string(*properties, "ConnectionType");
        const auto* id = plist::find_integer(*properties, "DeviceID");
        if (!connection || *connection != "USB" || !id) {
            continue;
        }
        const auto* serial = plist::find_string(*properties, "SerialNumber");
        devices.push_back({static_cast<uint32_t>(*id), serial ? *serial : std::string{}});
    }
    return devices;
}

net::Socket connect(uint32_t device_id, uint16_t port) {
    net::Socket socket = open_service();

    // usbmuxd expects the port in network byte order inside the integer.
    const auto swapped = static_cast<uint16_t>((port >> 8) | (port << 8));
    send_request(socket,
                 {{"MessageType", "Connect"},
                  {"DeviceID", static_cast<int64_t>(device_id)},
                  {"PortNumber", static_cast<int64_t>(swapped)}},
                 2);

    const plist::Dict response = receive_response(socket);
    const auto* result = plist::find_integer(response, "Number");
    if (!result || *result != 0) {
        throw net::NetError(std::format("The phone refused the USB connection (code {})", result ? *result : -1));
    }
    socket.set_no_delay(true);
    return socket;
}

} // namespace framebird::usbmux
