#include "framebird/net/adb.hpp"

#include "framebird/net/socket.hpp"

#include <algorithm>
#include <charconv>
#include <format>

namespace framebird::adb {
namespace {

using namespace std::chrono_literals;

constexpr auto kConnectTimeout = 500ms;
constexpr auto kReplyTimeout = 3000ms;

// The server's protocol: each request is its length as four hex digits and its text; each
// answer starts with OKAY or FAIL, followed by a string in the same form where one is due.
class Connection {
public:
    explicit Connection(uint16_t port) : socket_(net::Socket::connect_tcp("127.0.0.1", port, kConnectTimeout)) {}

    void request(std::string_view text) {
        const std::string packet = std::format("{:04x}{}", text.size(), text);
        socket_.write_all({reinterpret_cast<const uint8_t*>(packet.data()), packet.size()});
        expect_okay();
    }

    void expect_okay() {
        const std::string status = read(4);
        if (status == "FAIL") {
            throw net::NetError("adb: " + read_string());
        }
        if (status != "OKAY") {
            throw net::NetError("adb: unexpected answer");
        }
    }

    std::string read_string() {
        const std::string digits = read(4);
        uint32_t size = 0;
        const auto [end, error] = std::from_chars(digits.data(), digits.data() + digits.size(), size, 16);
        if (error != std::errc{} || end != digits.data() + digits.size()) {
            throw net::NetError("adb: malformed answer");
        }
        return read(size);
    }

private:
    std::string read(size_t size) {
        std::string text(size, '\0');
        socket_.read_exact({reinterpret_cast<uint8_t*>(text.data()), size}, kReplyTimeout);
        return text;
    }

    net::Socket socket_;
};

} // namespace

bool Device::on_cable() const {
    return !serial.starts_with("emulator-") && serial.find(':') == std::string::npos &&
           serial.find("._adb") == std::string::npos;
}

std::vector<Device> parse_devices(std::string_view list) {
    std::vector<Device> devices;
    while (!list.empty()) {
        const size_t end = std::min(list.find('\n'), list.size());
        const std::string_view line = list.substr(0, end);
        list.remove_prefix(std::min(end + 1, list.size()));
        const size_t tab = line.find('\t');
        if (tab != std::string_view::npos && tab > 0) {
            devices.push_back({std::string(line.substr(0, tab)), std::string(line.substr(tab + 1))});
        }
    }
    return devices;
}

std::vector<Device> Client::devices() const {
    Connection connection(port_);
    connection.request("host:devices");
    return parse_devices(connection.read_string());
}

void Client::share_port(const std::string& serial, uint16_t phone_port, uint16_t computer_port) const {
    const std::string transport = "host:transport:" + serial;
    const std::string from = std::format("tcp:{}", phone_port);
    const std::string to = std::format("tcp:{}", computer_port);
    {
        Connection connection(port_);
        connection.request(transport);
        connection.request("reverse:list-forward");
        // Lines of "<transport> <from> <to>".
        if (connection.read_string().find(std::format(" {} {}\n", from, to)) != std::string::npos) {
            return;
        }
    }
    Connection connection(port_);
    connection.request(transport);
    connection.request(std::format("reverse:forward:{};{}", from, to)); // the phone was reached
    connection.expect_okay();                                           // and agreed
}

void Client::stop_server() const {
    Connection(port_).request("host:kill");
}

} // namespace framebird::adb
