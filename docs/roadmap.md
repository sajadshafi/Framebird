# Roadmap

## Milestone 1: Foundation (in progress)

- [x] Repository structure, build system, coding conventions
- [x] Wire protocol v1, specified and implemented in C++ and Swift
- [x] Shared C++ core: sockets, usbmux tunnel, session state machine with heartbeat and reconnect
- [x] Windows desktop app: discovery (mDNS + USB), live preview, camera and quality selection, start/stop
- [x] Phone simulator for desktop development without a device
- [x] iPhone app: capture, hardware H.264 encode, Bonjour + TCP server, status UI
- [ ] First on-device test of the iPhone app (needs a Mac with Xcode)

## Milestone 2: Virtual camera

- [x] Windows 11: Media Foundation virtual camera (`MFCreateVirtualCamera`) with a COM media source, fed from the desktop app through shared memory
- [x] Windows: user-chosen camera name (⋯ → Rename camera)
- [ ] Windows: virtual camera in the MSIX/Store build. The elevated setup writes `HKLM`, which packaged apps can't do, so it needs a packaged registration path
- [ ] macOS: Camera Extension (CoreMedia I/O), fed through its sink stream
- [ ] Verify "Framebird Camera" in Zoom, Teams, Meet (browser), OBS and the Windows Camera app

## Android sender

- [x] Receiver connections: desktop listens, mutual TLS, pairing with a compared code, compatible with iPhones
- [x] Android app: discovery, pairing, preview, H.264 streaming, controls, reconnect, foreground service, diagnostics
- [x] USB cable through adb, and connecting without approval by default
- [ ] USB without USB debugging (Android Open Accessory needs its own Windows driver)
- [ ] Device matrix: one Pixel and two other brands, Android 10 to current (see [android.md](android.md))
- [ ] Signing key, Play listing and Data safety form
- [ ] Receiver in the macOS app
- [ ] 60 fps, 1440p and 4K, each after sustained tests on real phones
- [ ] White balance and separate lenses

## Milestone 3: macOS desktop app

- [ ] SwiftUI shell over `core` using Swift/C++ interop
- [ ] VideoToolbox decode, Metal preview
- [ ] Bonjour discovery and the usbmux Unix socket

## Milestone 4: Quality and resilience

- [ ] Hardware decode on Windows (D3D11 device manager with the H.264 MFT) and a GPU NV12 preview path
- [ ] Bandwidth-aware `Auto`: phone-side step down and recovery driven by send back-pressure
- [ ] Thermal-aware quality on the phone
- [x] Independent resolution (720p HD, 1080p FHD, 1440p QHD, 4K UHD) and frame-rate (24, 30, 60 fps) selection over USB and Wi-Fi, offered only where the phone and the output sustain it
- [x] Secondary Camera controls panel: orientation, light, ISO, exposure compensation, white balance, focus and zoom where the camera supports them
- [ ] Verify 4K and 60 fps formats in Zoom, Teams, Meet (browser), OBS and the Windows Camera app, and manual controls on front and rear cameras across iPhone models
- [ ] Bandwidth-aware Wi-Fi: measure the link and step down before frames drop, instead of only warning once they do
- [ ] Long-session soak tests: CPU/GPU, memory, phone temperature, sustained frame delivery

## Milestone 5: First release

- [ ] Guided first-run setup on both sides, including the USB driver check on Windows (Apple Devices / Apple Mobile Device Support)
- [ ] iPhone: use receiver connections on Wi-Fi, so its link is paired and encrypted like Android's
- [ ] Signed installers (MSIX for Windows, notarized DMG for macOS) and the App Store build
- [ ] Crash reporting that is opt-in and local-first

## Open decisions

These are carried over from the product brief and tracked here until resolved.

- Minimum iPhone and iOS versions. Current assumption: iOS 16+, because `Network.framework` and VideoToolbox low-latency encoding are mature there.
- The cleanest supported virtual-camera implementation on current Windows and macOS (Milestone 2 prototypes decide this).
- Which presets stay stable over long sessions on USB and Wi-Fi.
- When the iPhone app adopts pairing for Wi-Fi. The protocol and the desktop side exist.
- Distribution and support model for a free app.
