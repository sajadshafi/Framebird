# Framebird for Windows

Native C++20 app: Win32 window, Direct2D/DirectWrite drawing, Media Foundation H.264 decoding, and Windows 10+ DNS-SD for Wi-Fi discovery. No runtime dependencies beyond Windows itself.

```
src/
  main.cpp              entry point: COM/Media Foundation lifetime, command line
  app/                  Application (composition root), DeviceDirectory, ViewState, UiDispatcher
  ui/                   MainWindow, Canvas (Direct2D wrapper), theme tokens
  video/                H264Decoder, VideoPipeline, PreviewSink, FrameStore, NV12→BGRA
  platform/             mDNS browser, COM and HRESULT helpers, UTF-8 conversion
resources/              icon, version info, DPI-aware manifest
```

## Data flow

`DeviceDirectory` lists phones (USB first) → `Application` picks one and calls `Session::connect` → the session worker receives `VideoFrame`s → `VideoPipeline` decodes once and fans out to `FrameSink`s → `PreviewSink` converts to BGRA into the double-buffered `FrameStore` → `MainWindow` uploads the newest frame on paint.

The window renders `ViewState` and raises `ViewActions`; it holds no application state of its own.

## Command line

| Flag | Effect |
| --- | --- |
| `--connect host[:port]` | Skip discovery and connect to that address, e.g. the phone simulator |
| `--verbose` | Debug-level logging to the debugger output and stderr |

## USB on Windows

USB needs Apple's Mobile Device Service, which comes with the **Apple Devices** app from the Microsoft Store (or iTunes). Without it, Framebird still works over Wi-Fi, and the empty state tells the user how to enable USB.
