// framebird-receiver-probe: the desktop side of an Android connection, headless.
//
//   framebird-receiver-probe [--port 47391] [--loopback] [--mdns NAME] [--seconds N]
//                            [--pair yes|no|never] [--open] [--start] [--height 720] [--fps 30] [--portrait]
//                            [--save-frame FILE.bmp] [--quiet]
//
// Reads commands from standard input, one per line: start, stop, front, back, video H F,
// portrait, landscape, control ID VALUE, auto ID, disconnect, quit.
// With --seconds it runs for that long and takes no commands.
// Prints one event per line, "<event> key=value ...", for scripts to follow.
//
// --open lets phones in without pairing. --pair answers the pairing question on its own, so this
// is a test tool: it must never be left running on a network. Pairings are kept in memory only.

#include "platform/mdns_advertiser.h"
#include "platform/strings.h"
#include "platform/tls_server.h"
#include "video/h264_decoder.h"

#include <framebird/session/receiver.hpp>
#include <framebird/util/clock.hpp>
#include <framebird/util/log.hpp>

#include <mfapi.h>
#include <objbase.h>

#include <atomic>
#include <cstdio>
#include <format>
#include <fstream>
#include <iostream>
#include <set>
#include <sstream>
#include <string>

using namespace framebird;
using namespace framebird::protocol;

namespace {

std::mutex g_print_mutex;

template <typename... Args>
void print(std::format_string<Args...> format, Args&&... args) {
    const std::string line = std::format(format, std::forward<Args>(args)...);
    std::scoped_lock lock(g_print_mutex);
    std::printf("%s\n", line.c_str());
    std::fflush(stdout);
}

struct Options {
    uint16_t port = kReceiverPort;
    bool loopback = false;
    std::string mdns_name;
    int seconds = 0;
    std::optional<bool> pair = true;
    bool open = false;
    bool start = false;
    VideoChoice video;
    std::string save_frame;
};

// Writes the luma plane as a greyscale picture: enough to see orientation and content.
void save_bmp(const std::string& path, const video::DecodedFrame& frame) {
    const uint32_t stride = (frame.width + 3) & ~3u;
    std::vector<uint8_t> file(54 + 1024 + size_t{stride} * frame.height);
    const auto put = [&](size_t at, uint32_t value, int bytes) {
        for (int i = 0; i < bytes; ++i) {
            file[at + static_cast<size_t>(i)] = static_cast<uint8_t>(value >> (8 * i));
        }
    };
    file[0] = 'B';
    file[1] = 'M';
    put(2, static_cast<uint32_t>(file.size()), 4);
    put(10, 54 + 1024, 4);
    put(14, 40, 4);
    put(18, frame.width, 4);
    put(22, frame.height, 4);
    put(26, 1, 2);
    put(28, 8, 2);
    put(46, 256, 4);
    for (uint32_t i = 0; i < 256; ++i) {
        put(54 + i * 4, i | i << 8 | i << 16, 4);
    }
    for (uint32_t y = 0; y < frame.height; ++y) {
        const uint8_t* row = frame.y_plane + (frame.height - 1 - y) * frame.y_stride;
        std::copy_n(row, frame.width, file.begin() + 54 + 1024 + static_cast<ptrdiff_t>(size_t{y} * stride));
    }
    std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(file.data()),
                                                static_cast<std::streamsize>(file.size()));
}

class Probe final : public ReceiverDelegate, public SessionObserver {
public:
    explicit Probe(Options options)
        : options_(std::move(options)), tls_(L"Receiver Probe"), receiver_(receiver_options(), *this),
          session_(session_options(), *this, receiver_.connector()) {
        session_.set_video(options_.video);
        if (options_.start) {
            session_.start_stream();
        }
    }

    ~Probe() override { session_.disconnect(); }

    void run() {
        receiver_.start(options_.port, options_.loopback ? net::BindScope::Loopback : net::BindScope::AllInterfaces);
        std::unique_ptr<win::MdnsAdvertiser> advertiser;
        if (!options_.mdns_name.empty()) {
            const auto id = pairing::to_hex(std::span(tls_.fingerprint()).first(16));
            advertiser = std::make_unique<win::MdnsAdvertiser>(
                win::to_wide(options_.mdns_name), win::to_wide(kReceiverServiceType), receiver_.port(),
                win::MdnsAdvertiser::TxtRecords{
                    {L"txtvers", L"1"}, {L"pv", L"1"}, {L"id", win::to_wide(id)}, {L"os", L"windows"}});
        }
        print("listening port={} fingerprint={}", receiver_.port(), pairing::to_hex(tls_.fingerprint()));

        if (options_.seconds > 0) {
            std::this_thread::sleep_for(std::chrono::seconds(options_.seconds));
        } else {
            for (std::string line; std::getline(std::cin, line) && command(line);) {
            }
        }
        print("summary decoded={} undecodable={} keyframe_requests={}", decoded_.load(), undecodable_.load(),
              keyframe_requests_.load());
    }

private:
    static ReceiverOptions receiver_options() {
        ReceiverOptions options;
        options.computer_name = "Receiver probe";
        options.pairing_cooldown = std::chrono::milliseconds(0);
        return options;
    }
    static SessionOptions session_options() {
        SessionOptions options;
        options.client_name = "Receiver probe";
        options.client_id = "probe";
        return options;
    }

    bool command(const std::string& line) {
        std::istringstream in(line);
        std::string name;
        in >> name;
        int a = 0;
        int b = 0;
        in >> a >> b;
        if (name == "start") {
            session_.start_stream();
        } else if (name == "stop") {
            session_.stop_stream();
        } else if (name == "front" || name == "back") {
            session_.set_camera(name == "front" ? CameraPosition::Front : CameraPosition::Back);
        } else if (name == "video") {
            options_.video.height = static_cast<uint16_t>(a);
            options_.video.fps = static_cast<uint16_t>(b);
            session_.set_video(options_.video);
        } else if (name == "portrait" || name == "landscape") {
            options_.video.orientation = name == "portrait" ? Orientation::Portrait : Orientation::Landscape;
            session_.set_video(options_.video);
        } else if (name == "control" || name == "auto") {
            session_.set_control(session_.camera(), {static_cast<CameraControl>(a), name == "auto", b});
        } else if (name == "save") {
            save_next_ = true;
        } else if (name == "disconnect") {
            session_.disconnect();
        } else if (name == "quit") {
            return false;
        } else if (!name.empty()) {
            print("unknown command={}", name);
        }
        return true;
    }

    // ReceiverDelegate
    SecureLink secure(net::Socket socket, std::stop_token stop) override {
        SecureLink link = tls_.accept(std::move(socket), stop);
        print("secured phone={}", pairing::to_hex(link.peer));
        return link;
    }
    pairing::Fingerprint identity() override { return tls_.fingerprint(); }
    bool confirms_new_phones() override { return !options_.open; }
    bool is_trusted(const pairing::Fingerprint& phone) override {
        std::scoped_lock lock(trust_mutex_);
        return trusted_.contains(phone);
    }
    void trust(const pairing::Fingerprint& phone, const std::string&) override {
        std::scoped_lock lock(trust_mutex_);
        trusted_.insert(phone);
    }
    bool can_accept(const std::string&) override { return true; }
    std::unique_ptr<PairingPrompt> ask_to_pair(const std::string& name, const std::string& code) override {
        print("pairing code={} name={}", code, name);
        struct Answer : PairingPrompt {
            explicit Answer(std::optional<bool> a) : value(a) {}
            std::optional<bool> answer() override { return value; }
            std::optional<bool> value;
        };
        return std::make_unique<Answer>(options_.pair);
    }
    void on_attached(const DeviceEndpoint& endpoint) override {
        print("attached link={} name={}", endpoint.inbound_link, endpoint.name);
        session_.connect(endpoint);
    }

    // SessionObserver
    void on_state_changed(SessionState state, const std::string& detail) override {
        print("state {} {}", framebird::to_string(state), detail);
    }
    void on_device_info(const HelloAck& info) override {
        print("device name={} model={} app={}", info.device_name, info.device_model, info.app_version);
        for (const CameraCapabilities& camera : info.capabilities) {
            std::string modes;
            for (const ModeCapability& mode : camera.modes) {
                modes += std::format("{}x{}@{} ", mode.width, mode.height, mode.max_fps);
            }
            std::string controls;
            for (const ControlRange& range : camera.controls) {
                controls += std::format("{}[{}..{}] ", to_string(range.control), range.min, range.max);
            }
            print("camera {} modes={}controls={}", to_string(camera.camera), modes, controls);
        }
    }
    void on_stream_format(const StreamFormat& format) override {
        print("format {}x{}@{}", format.width, format.height, format.fps);
        win_scope();
        decoder_.configure(format);
        first_in_format_ = true;
    }
    void on_camera_state(const CameraState& state) override {
        std::string text;
        for (const ControlValue& value : state.controls) {
            text += std::format("{}={}{} ", to_string(value.control), value.automatic ? "auto:" : "", value.value);
        }
        print("camera_state {} {}", to_string(state.camera), text);
    }
    void on_video_frame(const VideoFrame& frame) override {
        const bool ok = decoder_.decode(frame, [&](const video::DecodedFrame& picture) {
            ++decoded_;
            if (first_in_format_) {
                first_in_format_ = false;
                print("picture {}x{}", picture.width, picture.height);
            }
            if (!options_.save_frame.empty() && (save_next_.exchange(false))) {
                save_bmp(options_.save_frame, picture);
                print("saved file={}", options_.save_frame);
            }
        });
        if (!ok) {
            ++undecodable_;
            const uint64_t now = monotonic_us();
            if (now - last_request_us_ > 500'000) {
                last_request_us_ = now;
                ++keyframe_requests_;
                session_.request_keyframe();
            }
        }
    }
    void on_device_status(const DeviceStatus& status) override {
        print("status battery={} charging={} thermal={}", status.battery_percent, status.charging,
              static_cast<int>(status.thermal));
    }
    void on_stats(const SessionStats& stats) override {
        if (stats.fps > 0) {
            print("stats fps={:.1f} kbps={:.0f} rtt_ms={:.1f} frames={}", stats.fps, stats.bitrate_kbps, stats.rtt_ms,
                  stats.frames_received);
        }
    }
    void on_remote_error(const Error& error) override {
        print("remote_error code={} message={}", static_cast<int>(error.code), error.message);
    }
    void on_phone_request(const PhoneRequest& request) override {
        print("phone_request streaming={} camera={} video={}",
              request.streaming ? (*request.streaming ? "yes" : "no") : "-",
              request.camera ? std::string(to_string(*request.camera)) : "-",
              request.video ? std::format("{}@{}", request.video->height, request.video->fps) : "-");
        if (request.camera) {
            session_.set_camera(*request.camera);
        }
        if (request.video) {
            session_.set_video({request.video->height, request.video->fps, request.video->orientation});
        }
        if (request.streaming) {
            *request.streaming ? session_.start_stream() : session_.stop_stream();
        }
    }

    static void win_scope() {
        thread_local const HRESULT initialized = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        (void)initialized;
    }

    Options options_;
    win::TlsServer tls_;
    std::mutex trust_mutex_;
    std::set<pairing::Fingerprint> trusted_;
    video::H264Decoder decoder_;
    bool first_in_format_ = false;
    std::atomic<bool> save_next_{true};
    std::atomic<uint64_t> decoded_{0};
    std::atomic<uint64_t> undecodable_{0};
    std::atomic<uint64_t> keyframe_requests_{0};
    uint64_t last_request_us_ = 0;
    Receiver receiver_;
    Session session_;
};

} // namespace

int main(int argc, char** argv) {
    Options options;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        const bool has_value = i + 1 < argc;
        if (arg == "--port" && has_value) {
            options.port = static_cast<uint16_t>(std::stoi(argv[++i]));
        } else if (arg == "--loopback") {
            options.loopback = true;
        } else if (arg == "--mdns" && has_value) {
            options.mdns_name = argv[++i];
        } else if (arg == "--seconds" && has_value) {
            options.seconds = std::stoi(argv[++i]);
        } else if (arg == "--pair" && has_value) {
            const std::string value = argv[++i];
            options.pair = value == "never" ? std::nullopt : std::optional(value == "yes");
        } else if (arg == "--open") {
            options.open = true;
        } else if (arg == "--start") {
            options.start = true;
        } else if (arg == "--height" && has_value) {
            options.video.height = static_cast<uint16_t>(std::stoi(argv[++i]));
        } else if (arg == "--fps" && has_value) {
            options.video.fps = static_cast<uint16_t>(std::stoi(argv[++i]));
        } else if (arg == "--portrait") {
            options.video.orientation = Orientation::Portrait;
        } else if (arg == "--save-frame" && has_value) {
            options.save_frame = argv[++i];
        } else if (arg == "--quiet") {
            set_min_log_level(LogLevel::Error);
        } else {
            std::fprintf(stderr, "unknown option %s; see the top of tools/receiver-probe/src/main.cpp\n", arg.c_str());
            return 2;
        }
    }

    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    MFStartup(MF_VERSION, MFSTARTUP_LITE);
    try {
        Probe(std::move(options)).run();
    } catch (const std::exception& error) {
        print("fatal {}", error.what());
        return 1;
    }
}
