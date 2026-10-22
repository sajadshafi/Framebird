#include "test.hpp"

#include "framebird/util/plist.hpp"

using namespace framebird;

TEST_CASE("plist: dictionary round-trips through XML") {
    plist::Dict dict{{"MessageType", "Connect"}, {"DeviceID", 4}, {"Note", "a < b & c"}};
    const auto value = plist::parse_xml(plist::to_xml(dict));
    CHECK(value.has_value());

    const auto* out = value->as_dict();
    CHECK(out != nullptr);
    CHECK(*plist::find_string(*out, "MessageType") == "Connect");
    CHECK(*plist::find_integer(*out, "DeviceID") == 4);
    CHECK(*plist::find_string(*out, "Note") == "a < b & c");
}

TEST_CASE("plist: parses a usbmuxd device list") {
    constexpr const char* kResponse = R"(<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
	<key>DeviceList</key>
	<array>
		<dict>
			<key>DeviceID</key>
			<integer>3</integer>
			<key>MessageType</key>
			<string>Attached</string>
			<key>Properties</key>
			<dict>
				<key>ConnectionType</key>
				<string>USB</string>
				<key>DeviceID</key>
				<integer>3</integer>
				<key>SerialNumber</key>
				<string>00008110-000A1B2C3D4E</string>
				<key>Reserved</key>
				<dict/>
				<key>Charging</key>
				<true/>
			</dict>
		</dict>
	</array>
</dict>
</plist>)";

    const auto value = plist::parse_xml(kResponse);
    CHECK(value.has_value());
    const auto* list = plist::find_array(*value->as_dict(), "DeviceList");
    CHECK(list != nullptr && list->size() == 1);

    const auto* properties = plist::find_dict(*(*list)[0].as_dict(), "Properties");
    CHECK(properties != nullptr);
    CHECK(*plist::find_string(*properties, "ConnectionType") == "USB");
    CHECK(*plist::find_integer(*properties, "DeviceID") == 3);
}

TEST_CASE("plist: malformed input is rejected") {
    CHECK(!plist::parse_xml("<plist><dict><key>a</key>").has_value());
    CHECK(!plist::parse_xml("not xml").has_value());
}
