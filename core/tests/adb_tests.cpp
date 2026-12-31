#include "test.hpp"

#include "framebird/net/adb.hpp"
#include "framebird/net/socket.hpp"

#include <thread>

using namespace framebird;

namespace {

// Stands in for the adb server: for each connection, expects requests and sends raw answers.
class FakeServer {
public:
    using Exchange = std::pair<std::string, std::string>; // request, answer

    explicit FakeServer(std::vector<std::vector<Exchange>> connections)
        : listener_(net::Listener::bind_tcp(0, net::BindScope::Loopback)), port(listener_.port()),
          thread_([this, connections = std::move(connections)] {
              for (const auto& exchanges : connections) {
                  net::Socket socket = listener_.accept();
                  for (const auto& [request, answer] : exchanges) {
                      std::string received(4 + request.size(), '\0');
                      socket.read_exact({reinterpret_cast<uint8_t*>(received.data()), received.size()});
                      matched = matched && received == std::format("{:04x}{}", request.size(), request);
                      socket.write_all({reinterpret_cast<const uint8_t*>(answer.data()), answer.size()});
                  }
                  ++served;
              }
          }) {}

    void finish() { thread_.join(); }

private:
    net::Listener listener_;

public:
    const uint16_t port;
    bool matched = true;
    int served = 0;

private:
    std::jthread thread_;
};

} // namespace

TEST_CASE("adb: lists phones and tells cables from emulators and Wi-Fi") {
    FakeServer server({{{"host:devices", "OKAY" "004b" "a1b2c3\tdevice\nd4\tunauthorized\nemulator-5554\tdevice\n192.168.1.9:5555\tdevice\n"}}});
    const auto devices = adb::Client(server.port).devices();
    server.finish();
    CHECK(server.matched);
    CHECK(devices.size() == 4);
    CHECK((devices[0] == adb::Device{"a1b2c3", "device"}));
    CHECK(devices[0].ready() && devices[0].on_cable());
    CHECK(devices[1].awaiting_permission() && !devices[1].ready() && devices[1].on_cable());
    CHECK(!devices[2].on_cable() && !devices[3].on_cable());
    CHECK(adb::parse_devices("").empty());
}

TEST_CASE("adb: shares a port once") {
    FakeServer server({
        {{"host:transport:a1", "OKAY"}, {"reverse:list-forward", "OKAY0000"}},
        {{"host:transport:a1", "OKAY"}, {"reverse:forward:tcp:47391;tcp:50000", "OKAYOKAY"}},
        {{"host:transport:a1", "OKAY"}, {"reverse:list-forward", "OKAY001b" "UsbFfs tcp:47391 tcp:50000\n"}},
    });
    const adb::Client client(server.port);
    client.share_port("a1", 47391, 50000);
    client.share_port("a1", 47391, 50000); // already there: only looks
    server.finish();
    CHECK(server.matched);
    CHECK(server.served == 3);
}

TEST_CASE("adb: failures are errors, not surprises") {
    FakeServer server({{{"host:transport:gone", "FAIL0010device not found"}}, {{"host:devices", "OKAYzzzz"}}});
    const adb::Client client(server.port);
    CHECK_THROWS(client.share_port("gone", 1, 1));
    CHECK_THROWS(client.devices());
    server.finish();
}
