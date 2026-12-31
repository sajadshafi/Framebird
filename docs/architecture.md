# Architecture

Framebird is a **phone app** (iPhone or Android) that owns the camera and encoder, and a **desktop app** that receives, decodes, previews and republishes the video. They share one small binary protocol ([protocol.md](protocol.md)) carried over a single TCP stream, whether the link is USB or Wi-Fi.

The diagram shows the iPhone. An Android phone replaces the left side and dials in instead: see [Android](#android-app-android).

```
 iPhone (Swift)                                     Desktop (C++)
┌──────────────────────────────┐                 ┌───────────────────────────────────────────┐
│ CameraCapture (AVFoundation) │                 │ DeviceDirectory                           │
│        │ CVPixelBuffer       │   Bonjour       │   ├─ MdnsBrowser   (Wi-Fi discovery)      │
│        ▼                     │ ◀────────────── │   └─ usbmux poll   (USB discovery)        │
│ VideoEncoder (VideoToolbox)  │                 │                │ DeviceEndpoint           │
│        │ H.264 AVCC          │   TCP :47390    │                ▼                          │
│        ▼                     │   via Wi-Fi or  │ Session  (core, worker thread)            │
│ StreamServer (Network.fw)    │ ◀─────────────▶ │   connect · handshake · heartbeat ·       │
│   NWListener + Bonjour       │   usbmux tunnel │   reconnect · commands                    │
└──────────────────────────────┘                 │                │ VideoFrame (AVCC)        │
                                                 │                ▼                          │
                                                 │ VideoPipeline                             │
                                                 │   H264Decoder (Media Foundation) → NV12   │
                                                 │   FrameConverter → BGRA                   │
                                                 │   FrameSink fan-out ─┬─ Preview (Direct2D)│
                                                 │                      └─ Virtual camera    │
                                                 └───────────────────────────────────────────┘
```

## Design rules

These follow directly from the product principles.

- **The iPhone is the server.** It listens on TCP port `47390` and advertises `_framebird._tcp` over Bonjour. USB uses the same listener: the desktop asks Apple's `usbmuxd` to tunnel a TCP connection to that port on the device. One code path covers both transports.
- **Android phones dial in.** The desktop listens on `47391` and advertises `_framebird-rx._tcp`. A `Receiver` authenticates phones, pairs them if the user wants to be asked, then hands the open connection to the same `Session` the iPhone uses. Only the first seconds of a connection differ.
- **An Android camera starts only with its user's agreement.** The desktop can ask; the phone decides.
- **Encode once, on the phone.** The phone sends H.264 encoded by VideoToolbox in hardware. The desktop never re-encodes. It decodes once and fans the decoded frame out to every sink.
- **One connection, one stream.** A session carries control messages and video on the same socket. TCP gives ordering and back-pressure; the phone drops frames rather than queueing when the socket is slow.
- **The core knows nothing about UI or OS media APIs.** `core/` depends only on the C++ standard library and sockets, so the Windows and macOS apps share it unchanged. Decoding, rendering, discovery and virtual cameras live in each platform app behind small interfaces.
- **State is explicit.** `Session` exposes `Idle → Connecting → Ready ⇄ Streaming`, plus `Reconnecting` and `Failed`. The UI renders state and never infers it.
- **Desired state survives reconnects.** The session remembers whether the user wanted video, which camera, which resolution, frame rate and orientation, and each camera's adjustments, and replays them after a dropped link. The user doesn't press Start again.
- **Offer only what the whole path delivers.** A resolution or frame rate is offered when the phone captures it, the connection carries it and the desktop output delivers it. Anything else is shown greyed out with the reason, and a choice that stops being possible (say, 4K after switching to a camera without it) falls back to Auto with an explanation, never silently. USB and Wi-Fi offer the same modes; a link that can't keep up shows as dropped frames, which the app reports with a lighter setting on offer.

## Desktop core (`core/`)

| Module | Responsibility |
| --- | --- |
| `util/byte_io` | Big-endian `ByteWriter` / `ByteReader` used by the protocol |
| `util/plist` | Minimal XML property-list reader and writer, needed by usbmux |
| `util/log` | Levelled logging with a pluggable sink |
| `net/socket` | RAII blocking TCP (and Unix-domain on POSIX) sockets with connect timeouts |
| `net/usbmux` | `usbmuxd` client: list attached iPhones and open a tunnel to a device port |
| `protocol/packet`, `protocol/messages` | Framing and typed messages, `std::variant` based |
| `protocol/channel` | Thread-safe send and single-reader receive of whole messages over a socket |
| `session/session` | Desktop connection lifecycle: handshake, heartbeat, reconnect with backoff, commands |
| `net/adb` | Client for the adb server: list Android phones on a cable and let them reach a port on this computer |
| `session/receiver`, `session/pairing` | Phones that dial in: accept, authenticate through a platform `ReceiverDelegate`, pair, and hand the link to a `Session` |
| `util/crypto` | SHA-256 and random bytes from the operating system |
| `session/quality` | `VideoPath`: which resolution and frame-rate combinations the phone, the connection and the desktop output all sustain, how `Auto` resolves, and why a combination is unavailable. Presets for older phones |
| `video/avc` | AVCC ↔ Annex-B conversion and parameter-set extraction |

### Threads

- **UI thread** (platform app): owns windows and rendering. It never blocks on the network.
- **Session worker** (one per session): connects, reads messages, sends heartbeats and reconnects. It calls `SessionObserver` from this thread.
- **Decode** runs on the session worker in milestone 1, which keeps the pipeline zero-queue: a frame is decoded as soon as it arrives, and the newest decoded frame replaces the previous one in the preview store. If decoding becomes a bottleneck, the pipeline can move to its own thread behind the same interface.
- Observer events that touch UI are marshalled with a `UiDispatcher` that posts closures to the window's message loop.

## Windows app (`desktop/windows/`)

| Folder | Contents |
| --- | --- |
| `app/` | `Application` (composition root), `DeviceDirectory`, `PhoneReceiver`, `CableLink` and `TrustedPhones` (Android), `UiDispatcher` |
| `ui/` | `MainWindow`, Direct2D/DirectWrite drawing, theme tokens and layout |
| `video/` | `H264Decoder` (Media Foundation MFT), `FrameConverter` (NV12 → BGRA), `VideoPipeline`, `FrameStore` |
| `platform/` | `MdnsBrowser` (Win10+ `DnsServiceBrowse`), `MdnsAdvertiser`, `TlsServer` (Schannel, key in CNG), COM and HRESULT helpers |

The window follows the interface direction: one compact window with a large preview, a status indicator, a connection chip, a camera selector, separate resolution and frame-rate selectors and one Start/Stop action. Selectors use native popup menus, so they're light and accessible. Controls that don't apply in the current state are hidden.

Camera adjustments live in a secondary **Camera settings** window (`ui/camera_controls_panel`), opened from the sliders button or ⋯ and laid out like iVCam's: one row per adjustment the active camera supports (exposure time, ISO, exposure compensation, white balance, tint, focus, zoom) with an icon, a pencil that switches between automatic and manual, a slider and a number box with arrows. A toolbar below shows the phone's battery and holds the light (each click one level brighter, then off), mirror, flip, camera switch, portrait/landscape and reset. Icons have tooltips. It uses native controls and only reacts to changes, so it costs nothing while idle. Changes go to the phone live; while a slider is dragged they're sent at most every 50 ms.

When delivery stays below 80 % of the stream's frame rate for five seconds, or a choice can't be met, a warning over the preview says so and offers Auto or the next lighter setting.

## iPhone app (`ios/`)

| Folder | Contents |
| --- | --- |
| `App/` | `FramebirdApp`, `AppModel` (composition root and state) |
| `Camera/` | `CameraCapture`: session configuration, camera switching, mode to format mapping, orientation, capabilities and native adjustments (ISO, exposure bias, white balance, focus, zoom, torch) |
| `Encoding/` | `VideoEncoder`: real-time VideoToolbox H.264, keyframe on demand, bitrate per preset |
| `Transport/` | `StreamServer`: `NWListener` + Bonjour, one client at a time, framing |
| `Protocol/` | Swift mirror of the wire protocol |
| `Device/` | `DeviceMonitor`: battery and thermal state |
| `UI/` | SwiftUI screens: status, local preview, permissions guidance |

The phone keeps the screen awake while streaming and steps an Auto quality down when the thermal state reaches `serious` (any quality at `critical`).

## Android app (`android/`)

Two Gradle modules. `:core` is plain Kotlin and holds everything that can be tested without a phone; `:app` is what needs Android.

| Package | Contents |
| --- | --- |
| `core/protocol`, `core/pairing` | Kotlin mirror of the wire protocol and the pairing code |
| `core/transport` | `TlsConnector` (dials, pins the certificate), `StreamLink` (one writer thread, control before video, at most 4 queued frames) |
| `core/session` | `SenderSession`: connect, pair, the user's agreement, reconnect, commands |
| `core/video` | AVC parsing, quality policy, orientation and camera-control arithmetic |
| `app/camera` | CameraX with Camera2 interop: what each camera offers, and applying adjustments |
| `app/video` | OpenGL renderer (one camera texture to preview and encoder), `AvcEncoder` (MediaCodec) |
| `app/net` | NSD discovery and the phone's key |
| `app/app` | `AppController` (composition root), settings, device status, foreground service |
| `app/ui` | Compose screens |

Threads: UI, one OpenGL thread for camera frames, one encoder thread, and a reader and a writer per connection. Nothing waits for the network: when two frames are queued, or the desktop's answer to a ping is over 400 ms late, the renderer stops giving pictures to the encoder until it has caught up. Building, testing and known limits: [android.md](android.md).

## Virtual camera

The virtual camera is a `FrameSink`, so it receives the same decoded frames as the preview.

### Windows 11

```
 Framebird.exe (user session)                   Frame Server service (session 0)
┌─────────────────────────────┐               ┌───────────────────────────────────┐
│ VideoPipeline ─▶ CameraSink │   shared      │ FramebirdCamera.dll               │
│                 (NV12 copy) │ ── section ─▶ │  Activator → MediaSource          │ ─▶ Teams, Meet,
│ VirtualCamera               │  2 NV12 slots │   → MediaStream → FrameReader     │    Zoom, OBS…
│  (MFCreateVirtualCamera)    │               │     scale · letterbox · 30 fps    │
└─────────────────────────────┘               └───────────────────────────────────┘
```

- **`FramebirdCamera.dll`** (`desktop/windows/camera/`) is a COM media source with one NV12 stream. It offers the modes in `kOutputModes` (`src/vcam/shared_frames.h`): 1080p, 720p and 360p at 30 fps first, then 1440p and 4K at 30 fps, and 1080p, 720p, 1440p and 4K at 60 fps. The app derives its output limits from the same table, so the quality menus never offer more than other apps can receive. Portrait video is delivered upright with bars at the sides. Frame Server loads the DLL whenever an app opens the camera.
- **`VirtualCamera`** (`src/vcam/`) calls `MFCreateVirtualCamera` with system lifetime: once published, the camera stays registered like a driver-based one, also while Framebird is closed or restarting (apps then get the idle picture). A session-lifetime camera would be re-created on every launch, and apps holding the old device stop receiving frames until they're restarted. Publishing again under the same name reopens the existing device. The name is the user's choice (⋯ → Rename camera), stored in `HKCU\Software\BirdsCode\Framebird`. Renaming re-creates the device under the new name. Because the device outlives the app, the name it was registered under is recorded in `HKCU\Software\BirdsCode\Framebird\VirtualCamera`, and a device left under another name (renamed while Framebird was closed) is removed before the new one is created. Windows appends " (Windows Virtual Camera)" to the name apps see.
- **Frames** travel through the named section `Global\FramebirdCameraFrames.v2` (two 4K NV12 slots), because Frame Server runs as a service in session 0. Only services may create `Global\` objects, so the media source creates it and the app opens it. The app writes each decoded picture into the slot the source isn't reading; a per-slot sequence number detects torn reads. The layout is in `src/vcam/shared_frames.h`.
- **Idle picture:** without a frame in the last 1.5 s (Framebird stopped, or not streaming), the source sends a dark frame with the Framebird lens mark, so apps never freeze or error.
- **One-time setup:** a virtual camera source must be registered machine-wide, so the first launch offers to set it up. `Framebird.exe --install-camera` runs elevated, copies the DLL to `%ProgramData%\Framebird` (readable by Frame Server, writable only by administrators) and registers its CLSID in `HKLM`. `--uninstall-camera` reverses it.

### macOS 13+

A CoreMedia I/O Camera Extension embedded in the app, fed through its sink stream. See the [roadmap](roadmap.md).

## Privacy

Video only travels over the link the user chose: the USB cable or the local network. Nothing is sent to a server, and no account is required. Android connections are encrypted, and the phone recognises its computers; any phone on the network may connect unless the user wants to be asked; the iPhone's Wi-Fi link is neither yet (see [protocol.md](protocol.md#what-this-protects-and-what-it-doesnt)). The desktop app shows exactly which device it is connected to and has a one-click stop.
