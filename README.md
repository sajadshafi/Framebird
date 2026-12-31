<p align="center"><img src="assets/brand/framebird-logo.svg" width="420" alt="Framebird by BirdsCode"></p>

# Framebird

**Your phone camera, ready on your computer.**

Framebird turns an iPhone or Android phone into a quiet, dependable camera for calls, streams and recordings. The phone captures and encodes video, and the desktop app connects over USB or same-network Wi-Fi, shows a live preview and presents the camera to other apps.

Designed by **BirdsCode**. Free to download and use.

## Repository layout

| Path | What lives there | Language |
| --- | --- | --- |
| [`core/`](core) | Shared desktop engine: wire protocol, sockets, USB (usbmux) tunnel, session state machine, H.264 helpers | C++20 |
| [`desktop/windows/`](desktop/windows) | Windows desktop app: Win32 + Direct2D UI, Media Foundation decoding, mDNS discovery | C++20 |
| [`desktop/macos/`](desktop/macos) | macOS desktop app (planned): SwiftUI shell over `core`, VideoToolbox decoding, Camera Extension | Swift / C++ |
| [`ios/`](ios) | iPhone app: AVFoundation capture, VideoToolbox H.264 encoding, Bonjour + TCP server | Swift |
| [`android/`](android) | Android app: CameraX capture, MediaCodec H.264 encoding, encrypted connection over Wi-Fi or a USB cable | Kotlin |
| [`tools/receiver-probe/`](tools/receiver-probe) | The Windows receiver without a window, to test the Android app from a script | C++20 |
| [`tools/phone-simulator/`](tools/phone-simulator) | Simulated iPhone that speaks the real protocol, so the desktop app can be developed without a phone | C++20 |
| [`docs/`](docs) | Architecture, wire protocol and roadmap | Markdown |
| [`assets/brand/`](assets/brand) | Logo and interface concept | SVG |

## Building on Windows

Requirements: Visual Studio 2022 or newer with the **Desktop development with C++** workload (MSVC, Windows SDK, CMake and Ninja are all included).

```powershell
./scripts/build.ps1            # Debug build + tests
./scripts/build.ps1 -Release   # Release build
```

The script enters the Visual Studio developer environment, configures with CMake presets and runs the core tests. Outputs land in `build/<preset>/`.

### Trying it without an iPhone

```powershell
./build/windows-debug/tools/phone-simulator/framebird-phone-sim.exe
./build/windows-debug/desktop/windows/Framebird.exe --connect 127.0.0.1:47390
```

The simulator streams a generated test pattern over the real protocol and also advertises itself over mDNS, so the desktop app usually finds it on its own.

## Building the iPhone app

The iPhone project is described with [XcodeGen](https://github.com/yonaskolb/XcodeGen) so no generated Xcode files are checked in. On a Mac:

```bash
cd ios && xcodegen && open Framebird.xcodeproj
```

## Building the Android app

Requirements: JDK 17 and the Android SDK with platform 36 (`ANDROID_HOME`, or `sdk.dir` in `android/local.properties`).

```powershell
cd android
./gradlew :app:installDebug    # onto a connected phone or emulator
./gradlew :core:test           # tests that need no phone
```

Open Framebird on both and choose the computer on the phone; no approval is needed. A USB cable needs USB debugging. More in [Android app](docs/android.md).

## Documentation

- [Architecture](docs/architecture.md): components, threads and data flow
- [Wire protocol](docs/protocol.md): framing and message reference shared by every app
- [Roadmap](docs/roadmap.md): milestones toward the first release and open decisions
- [Testing on a real iPhone](docs/testing-on-iphone.md): install a CI build with Sideloadly, no Mac needed
- [Publishing to the Microsoft Store](docs/publishing-windows.md): one-time setup, then `git tag v1.2.3` releases
- [Android app](docs/android.md): build, test, release, and what has been verified
- [Branching and releases](docs/branching.md): Git Flow lite, step-by-step release and hotfix commands
