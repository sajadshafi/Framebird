# Android app

The Android app (`android/`) sends a phone's camera to the desktop app over Wi-Fi or a USB cable. How it's put together is in [architecture.md](architecture.md#android-app-android), and how it connects in [protocol.md](protocol.md#receiver-connections).

## Using it

1. On the computer: open Framebird. Windows asks once whether it may use the network. Allow it for the kind of network you're on; "Public" is what Windows calls most home networks unless you changed it.
2. On the phone: open Framebird, allow the camera, and choose the computer. If it isn't listed, use **Enter address** with the address the computer shows under ⋯ → **Android phones**. Guest Wi-Fi and many office networks keep devices apart; neither way works there.
3. Press **Start camera**.

Next time the phone connects by itself while Framebird is open, and waits for Start.

Any phone on the same network may connect. On a shared network, turn on ⋯ → **Android phones** → **Ask before a new phone connects**: a new phone then needs the same six digits confirmed on both screens. What that protects is in [protocol.md](protocol.md#what-this-protects-and-what-it-doesnt).

### USB cable

1. On the phone, once: Settings → About → tap **Build number** seven times, then turn on **USB debugging** in Developer options.
2. Plug the phone into the computer, with Framebird open on both.
3. The phone asks **Allow USB debugging?** the first time. Tick "Always allow" and tap Allow.

The phone connects by itself and shows "USB cable". USB debugging lets a computer you allowed control the phone, so allow only your own.

### In OBS and other apps

- Choose the camera named in Framebird's ⋯ menu, "Framebird Camera" unless you renamed it. After a rename, choose it again: to Windows it's a new device.
- Windows gives this camera to one app, and one source, at a time. To use it in several OBS scenes, add it once and use **Add existing** in the others.

## Building

JDK 17 and the Android SDK with `platforms;android-36` and `build-tools;36.0.0`. Point `ANDROID_HOME` at the SDK, or write `sdk.dir=...` into `android/local.properties`.

```powershell
cd android
./gradlew :app:installDebug
```

Kotlin and lint warnings are errors.

## Testing

| What | Command | Needs |
| --- | --- | --- |
| Protocol, pairing, session, quality policy | `./gradlew :core:test` | nothing |
| The phone's code against the real Windows receiver | the same, with `FRAMEBIRD_RECEIVER_PROBE` set to the path of `framebird-receiver-probe.exe` | a Windows build |
| Discovery, encoder, picture shape, key store, screens | `./gradlew :app:connectedDebugAndroidTest` | phone or emulator |

The device tests uninstall the app when they finish, including its pairings.

`tools/receiver-probe` is the Windows receiver without a window. It pairs, starts streams, takes commands on standard input and prints what arrives, so a phone can be tested from a script:

```powershell
./build/windows-release/tools/receiver-probe/framebird-receiver-probe.exe --loopback --pair yes --save-frame frame.bmp
```

An emulator reaches the computer at `10.0.2.2`. Its network doesn't pass mDNS, so use **Enter address** there, or start Framebird with `--cable-to-emulators` to test the cable route. `framebird-receiver-probe --open` lets phones in without a code. Use a Release build of the desktop for anything about speed: a Debug build can't convert 720p30 in time.

## Releasing

```powershell
cd android
./gradlew :app:bundleRelease "-Pframebird.version=0.3.0" "-Pframebird.build=3"
cd ..
./scripts/sign-android.ps1 -Bundle android/app/build/outputs/bundle/release/app-release.aab
```

The script creates the upload key the first time and asks for its password. To sign during the build instead, set `FRAMEBIRD_KEYSTORE`, `FRAMEBIRD_KEY_ALIAS`, `FRAMEBIRD_KEYSTORE_PASSWORD` and `FRAMEBIRD_KEY_PASSWORD`.

`framebird.build` must rise with every upload. Without a key the build still succeeds, but the package is unsigned and can't be installed or published. The key is never stored in the repository; losing it means users can't update, unless Play App Signing holds it.

Before the first Play release: create the key, extend the [privacy policy](https://framebird.sajadshafi.dev/privacy/) to Android, fill in the Data safety form (nothing collected, nothing shared), and declare the camera foreground service with a short video of it.

## What is offered

| | |
| --- | --- |
| Modes | 720p and 1080p, at 24 or 30 fps, landscape or portrait. Only those the camera and the encoder both report |
| Cameras | the main rear and front camera |
| Controls | zoom, light, exposure compensation, ISO, shutter, focus, mirror, upside down. Only those the camera reports |
| Not offered | 60 fps, 1440p, 4K, white balance, separate lenses, sound |

To add a mode, extend `CameraCatalog.MODES` after a 30-minute run on real phones, not before.

## What has been verified

29 December 2026, on the Android 16 emulator (API 36, x86_64, software H.264 encoder) and Windows 11. A OnePlus Nord 5G streamed 1080p over Wi-Fi with an earlier build; the fixes made after that (picture shape, cable, no approval) have **not run on a real phone yet**.

| Check | Result |
| --- | --- |
| 720p30, rear camera, 30 minutes | 54,000 frames, 29.8 fps on average, app memory steady at 90–94 MB (debug build) |
| 1080p30, front camera, 30 minutes | 29.1 fps on average, but uneven: 19% of one-second samples were below 25 fps. Memory steady at 43–46 MB (release build) |
| 24 fps, portrait, both cameras | right size, orientation and mirroring in the decoded picture |
| Round trip to the desktop | 3–20 ms over the emulator's network. End-to-end latency was not measured |
| A desktop too slow for the video | lag stays at about 0.7 s instead of growing |
| Pairing and streaming with the real Windows app | works, including reconnecting after the desktop restarts |
| Computer with another certificate at a paired address | refused, nothing sent |
| Stop from the phone, notification and computer; Start asked for by the computer | works |
| App in the background while sending; network lost and back | keeps sending; carries on by itself |
| Camera permission revoked while sending | Android ends the app, the camera is released, and the app asks again when opened |
| All offered controls | set from the computer, read back, and reset on the phone. Visible effect not judged: the emulator's camera isn't a real one |
| A camera that only delivers 4:3 | cropped to 16:9; a circle stays round (it was 1.34 times too wide before) |
| Cable route, through adb to the emulator | connects by itself on first launch without a code, 30 fps at the Windows camera, resumes within 7 s after the link was cut |
| Text at 200% | everything reachable |

Still to do before calling any phone supported:

- One Pixel and two other brands, including Android 10: hardware encoders, both cameras, every control, 30 minutes per mode with temperature and battery.
- Discovery, roaming and latency on real Wi-Fi. The two halves of discovery were tested apart (Android finding an advertised service, Windows answering queries), never together.
- Incoming calls, other apps taking the camera, TalkBack by hand.
- The workflow in `.github/workflows/android.yml` has not run yet.
