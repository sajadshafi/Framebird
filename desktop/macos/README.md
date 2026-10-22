# Framebird for macOS (planned, Milestone 3)

The macOS app reuses everything platform-neutral from [`core/`](../../core) and adds a native shell. Nothing is built here yet. This page records the agreed design so the work can start from it.

| Concern | macOS implementation |
| --- | --- |
| UI | SwiftUI window matching the Windows layout: preview, status, connection chip, camera and quality menus, Start/Stop |
| Session, protocol, usbmux | `framebird::core` through Swift/C++ interop (Xcode 15+) |
| USB | usbmuxd over the Unix socket `/var/run/usbmuxd` (already supported by `net::Socket::connect_unix`) |
| Wi-Fi discovery | `NWBrowser` for `_framebird._tcp` |
| Decode | `VTDecompressionSession` (hardware), fed AVCC directly with no Annex-B conversion |
| Preview | `CAMetalLayer`, or `AVSampleBufferDisplayLayer` for zero-copy |
| Virtual camera | CoreMedia I/O Camera Extension embedded in the app bundle (macOS 13+), fed through its sink stream |

Suggested layout once work begins:

```
desktop/macos/
  project.yml              XcodeGen spec (app + camera extension targets)
  Framebird/               SwiftUI app
  CameraExtension/         CMIO extension
  Bridge/                  thin C++ facade over core for Swift interop
```
