# Framebird for Windows

Native C++20 app: Win32 window, Direct2D/DirectWrite drawing, Media Foundation H.264 decoding, and Windows 10+ DNS-SD for Wi-Fi discovery. No runtime dependencies beyond Windows itself.

```
src/
  main.cpp              entry point: COM/Media Foundation lifetime, command line
  app/                  Application (composition root), DeviceDirectory, ViewState, UiDispatcher
  ui/                   MainWindow, Canvas (Direct2D wrapper), theme tokens
  video/                H264Decoder, VideoPipeline, PreviewSink, FrameStore, NV12→BGRA
  vcam/                 VirtualCamera (MFCreateVirtualCamera), CameraSink, shared frame layout
  platform/             mDNS browser, COM and HRESULT helpers, UTF-8 conversion
camera/                 FramebirdCamera.dll: the media source behind "Framebird Camera"
resources/              icon, version info, DPI-aware manifest, rename dialog
```

## Data flow

`DeviceDirectory` lists phones (USB first) → `Application` picks one and calls `Session::connect` → the session worker receives `VideoFrame`s → `VideoPipeline` decodes once and fans out to `FrameSink`s → `PreviewSink` converts to BGRA into the double-buffered `FrameStore` → `MainWindow` uploads the newest frame on paint.

The window renders `ViewState` and raises `ViewActions`; it holds no application state of its own.

## Command line

| Flag | Effect |
| --- | --- |
| `--connect host[:port]` | Skip discovery and connect to that address, e.g. the phone simulator |
| `--verbose` | Debug-level logging to the debugger output and stderr |
| `--install-camera` | Elevated helper: installs and registers `FramebirdCamera.dll` (the app runs it for you) |
| `--uninstall-camera` | Elevated helper: unregisters the camera and removes the installed DLL |

## Using Framebird in other apps

On Windows 11, Framebird adds a camera that Teams, Meet (in the browser), Zoom, OBS and the Camera app can select. It's listed as **Framebird Camera (Windows Virtual Camera)** unless you rename it (⋯ → **Rename camera**); Windows adds the part in brackets to every virtual camera.

- **First launch:** Framebird offers a one-time setup, and Windows asks for administrator permission because a camera source is registered for the whole machine. If you skip it, it stays available under ⋯ → **Set up Framebird Camera**.
- The camera stays available even while Framebird is closed, like a regular webcam. Apps show a dark idle picture until Framebird streams, and pick the video up again by themselves after the phone is unplugged and plugged back in, or after Framebird restarts.
- If it doesn't appear, check **Settings › Privacy & security › Camera › Let desktop apps access your camera**, then restart the app you're calling from: most apps only list cameras when they start.
- For development, `regsvr32 FramebirdCamera.dll` from an elevated prompt registers the build output directly. Keep the build somewhere Frame Server (Local Service) can read, not under `C:\Users`.

## USB on Windows

Android phones connect through adb, which the packages carry in `adb\` (`scripts/copy-adb.ps1` takes it from the Android SDK; a development build uses `ANDROID_HOME`). The phone needs USB debugging, see [Android app](../../docs/android.md#usb-cable).

iPhones need Apple's Mobile Device Service, which comes with the **Apple Devices** app from the Microsoft Store (or iTunes). Without it, Framebird still works over Wi-Fi, and the empty state tells the user how to enable USB.

Only one Framebird runs at a time; starting it again brings the window forward.
