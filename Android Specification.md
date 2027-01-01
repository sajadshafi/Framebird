# Framebird for Android — Complete Product Specification

> **Status:** Implemented for Windows, tested on an emulator only (29 December 2026) · **Scope:** Android phone camera sender for Framebird desktop receivers
>
> Real phones, the macOS receiver, signing and the Play listing are still open. See [Implementation decisions](#implementation-decisions) and `docs/android.md`.

## Product summary

Framebird for Android turns an Android phone into a dependable live camera for Windows and Mac. The phone captures and hardware-encodes video; the desktop receives and decodes it, shows a preview, and exposes supported virtual-camera output. Android must interoperate with Framebird’s existing desktop apps and protocol v1. Video stays on the selected local link; no account, cloud relay, or subscription is required.

## Goals and boundaries

- Provide live front and rear camera video to Framebird desktop.
- Discover desktop receivers on the same local network, then connect with explicit user approval.
- Use Android camera and hardware encoder capabilities and report actual supported modes.
- Support reliable reconnect, quality changes, camera switching, and live controls.
- Wi-Fi is the baseline. Android USB is out of scope until a reliable cross-platform transport is proven; iPhone’s USB tunnel does not imply Android support.
- Exclude cloud transport, recording/editing, effects, multi-camera, and remote access from the first release.

## Users and core flow

1. Install Framebird on the phone and computer.
2. Grant camera access after an explanation that video goes to a paired local computer.
3. Select a discovered receiver and confirm pairing.
4. See a local preview and Ready state.
5. Start the camera, choose Framebird Camera in the desktop calling/streaming app, and stop from either app.

## Platform proposal

- Kotlin, Jetpack Compose, Material 3; lifecycle-aware state and coroutines/Flow.
- Proposed minimum Android 10 (API 29), subject to prototype validation; target the current stable API at release.
- Require Camera2 camera access and an AVC/H.264 encoder. Validate Pixel and non-Pixel devices before publishing a support list.
- Publish signed Android App Bundle through Google Play and provide an internal testing artifact.
- Application ID `dev.sajadshafi.framebird`, as registered in Google Play. The Kotlin packages stay `com.birdscode.framebird`.

## Screens and behavior

### Main screen

Show live preview, receiver name, transport, clear state (Searching, Pairing, Ready, Streaming, Reconnecting, Error), camera switch, quality selector, and one prominent Start/Stop action. When no receiver is found, show same-Wi-Fi guidance and retry. Manual address entry is available; it goes through the same pairing and encryption as a discovered computer. Never imply that a stream is active when it is not.

### Permissions and onboarding

Request camera permission only when setup needs it. Ask only for permissions required by the selected Android version and discovery implementation. Do not request microphone, location, contacts, or storage absent a concrete need. Explain denied and permanently denied states and offer the system settings action. Explain local video handling in plain language.

### Pairing and receiver management

The first connection shows the same six-digit code on both screens, and both users confirm it. Each side stores the other's certificate fingerprint and offers Forget. Start is always explicit, and one receiver is active at a time.

### Camera controls

Expose only capabilities reported by the active camera and supported by the receiver: front/rear and supported lens, torch, zoom, focus, exposure compensation and ISO/shutter. White balance and choosing separate lenses are later work and not offered. Controls show current values and Auto/Reset. Hide unsupported controls. Label digital zoom honestly. Orientation offers portrait/landscape. Warn if a change requires capture reconfiguration. Camera switches must not unexpectedly reset unrelated settings.

### Quality

Start at Auto. Resolution and frame rate are independently selectable, but only offer combinations supported by capture, encoder, transport, protocol, and desktop output. The first release offers 720p and 1080p at 24/30 fps, where the camera and encoder support them; enable 60 fps or higher resolutions only after end-to-end measurement. Show active quality and explain fallback. If delivery remains below 80% of target for five seconds, offer Auto or a lighter mode. Never claim a requested mode remains active after fallback.

### Settings and help

Provide receiver management, screen-awake preference, privacy, app version, help, and opt-in scrubbed diagnostics export. Keep advanced and desktop-only settings out of the phone UI.

## Architecture

```text
android/
  core/         Plain Kotlin, testable without a phone
    protocol/   Protocol-v1 codec and typed messages
    pairing/    Commitment, code and fingerprints
    discovery/  Validation of advertised computers
    transport/  TLS connection and bounded sending
    session/    State machine, consent, commands, reconnect
    video/      AVC parsing, quality policy, camera arithmetic
  app/          What needs Android
    camera/     CameraX preview, Camera2 capabilities and controls
    video/      OpenGL renderer and MediaCodec AVC encoder
    net/        Android NSD discovery and the phone's key
    app/        Composition root, DataStore settings, foreground service
    diagnostics/ Privacy-safe event list
    ui/         Compose screens
```

Keep UI, camera, encoder, protocol, and transport boundaries separate. No camera, encoder, or socket work on the main thread. Use bounded queues and latest-frame-wins behavior; never build latency by buffering stale video. One session coordinator owns one active receiver. Use DataStore for local preferences and trusted receiver IDs; never persist video.

- **Camera:** CameraX for preview/lifecycle; Camera2 interop for manual controls and capability discovery. Prototype concurrent preview and encoded capture on target devices.
- **Encoding:** MediaCodec AVC hardware encoder with negotiated profile/level, bitrate, timestamps, rotation, codec config, and keyframes. Software fallback only if tested and clearly reported.
- **Discovery:** Android NSD/mDNS for `_framebird-rx._tcp`, validate TXT metadata, release multicast lock immediately after discovery.
- **Transport:** mutual TLS over TCP to the receiver the user chose, with bounded connect/read/write timeouts and back-pressure handling.
- **Lifecycle:** Explicit session states `Idle → Discovering → Pairing → Ready ⇄ Streaming`, plus `Reconnecting` and `Failed`. Restore desired settings on reconnect.

## Interoperability and protocol

Implement the framing and typed messages in the repository’s protocol v1 document: `FBRD` magic, version 1, big-endian fields, 12-byte header, 8 MiB maximum payload. Kotlin codec tests must compare byte-for-byte with C++ and Swift golden cases. Validate lengths, enum values, UTF-8 and malformed packets; skip unknown message types and tolerate supported trailing fields.

**Topology (resolved, see below):** iPhone is the TCP server and advertises `_framebird._tcp`; desktop discovers phones and connects. Android-as-client needs the desktop to advertise/listen as a receiver, or Android must instead expose a discoverable server. Preferred spike: add receiver advertisement and accept either topology on desktop while retaining protocol v1 message compatibility. Specify service type, TXT keys, ports, version negotiation, and collision behavior in `docs/protocol.md` before app implementation.

Handshake and commands must cover platform/device label, capabilities, start/stop, camera/lens, quality, orientation, supported controls, heartbeat, keyframe request, and errors. Keep one TCP stream for control and video, one receiver per session, and stop sending immediately after disconnect. Pairing, authentication and encryption are specified under "Receiver connections" in `docs/protocol.md`, with a threat assessment. An independent security review is still advisable before a public release.

## Capture, streaming, and lifecycle

Capture only after explicit Start. Use a low-latency AVC encoder, monotonic timestamps, correct rotation, codec configuration and keyframe handling required by the desktop. Do not encode audio. Bound buffers; drop old frames under back-pressure. On link loss, show Reconnecting, retry with bounded exponential backoff, restore desired state, and stop retrying when user stops.

When backgrounded during an active stream, use a foreground service with persistent notification and Stop action; start it only after explicit user action. Release camera, encoder, socket, multicast lock, and service on stop, permission revocation, or fatal error. Keep screen awake only during streaming if enabled. Observe thermal pressure and encoder errors; Auto can step down with a visible reason.

## Security, privacy, accessibility

- No cloud video, account, or video analytics.
- Request only camera and required discovery/network permissions.
- Never log frame payloads, pairing secrets, or raw identifiers in shared diagnostics.
- No cleartext transport: every Android connection is mutual TLS with pinned certificates. The assessment of LAN interception is in `docs/protocol.md`.
- Show active-stream state and provide reliable Stop from the app and notification.
- Support TalkBack labels/state announcements, scalable text, contrast, reduced motion, 48 dp touch targets, keyboard navigation, and state cues beyond color. Keep strings localizable; English first.

## Provisional performance goals

- Main screen interactive within 2 seconds on supported hardware.
- First preview within 2 seconds after permission/camera initialization in normal conditions.
- Sustain verified 720p30 for 30 minutes without unbounded queues or persistent thermal throttling.
- Target under 150 ms end-to-end latency on healthy local Wi-Fi, measured at desktop; report actual results rather than promise universally.
- Track frame rate, drops, bitrate, memory, temperature, battery use, and latency for each advertised mode.

## Failure handling

| Condition | User feedback and recovery |
|---|---|
| Permission missing/revoked | Explain, offer permission request/settings; stop capture immediately if revoked |
| No receiver | Same-network guidance and retry |
| Incompatible receiver | Explain required update; do not stream |
| Camera busy/unavailable | Explain, retry or switch lens |
| Encoder unavailable | Use only a tested fallback or report unsupported |
| Wi-Fi loss | Reconnecting state, bounded retries, restore desired state |
| Unstable quality | Show active fallback and reason; offer Auto/lighter mode |
| Thermal pressure | Warn, reduce Auto quality, recover when stable |
| Stop/process failure | Release all resources and return to Ready/Error |

## Testing and acceptance

### Automated checks

- Golden protocol tests for every message plus malformed and oversized packets.
- State-machine tests for discovery, timeout, heartbeat, reconnect, stop, and restoration.
- Discovery parser tests for missing/invalid TXT records and duplicates.
- Encoder tests for config, keyframes, timestamps, back-pressure, and teardown.
- UI tests for permissions, pairing, streaming, and failure states.

### Device matrix

Test one Pixel and at least two non-Pixel OEM phones across minimum/current Android versions. Test both cameras, orientation, app backgrounding, incoming interruptions, permission revocation, Wi-Fi roaming/loss, thermal behavior, long sessions, battery, TalkBack, and large fonts. Verify Android-to-Windows and Android-to-macOS streams and that existing iPhone-to-desktop behavior remains intact.

### Release criteria

- New user reaches a desktop preview without external instructions.
- Stream appears in desktop preview and supported virtual-camera consumers.
- All advertised modes pass sustained end-to-end tests.
- Stop, disconnect, permission revocation, and lifecycle transitions reliably release resources.
- Play listing, privacy policy, Data safety declaration, signing, and diagnostics accurately describe local video handling.

## Delivery plan

1. **Architecture spike:** prove receiver discovery/topology, CameraX + MediaCodec capture, protocol compatibility, and pairing security.
2. **Protocol foundation:** Kotlin codec, golden tests, protocol docs and backward-compatible desktop receiver discovery.
3. **Wi-Fi MVP:** preview, discovery, pairing/start, AVC stream, Stop and reconnect; verified 720p30/1080p30 only.
4. **Controls and resilience:** camera switch, orientation, supported controls, Auto, thermal/network warnings, foreground service.
5. **Hardening:** OEM matrix, accessibility, privacy/security review, measurements, store materials.
6. **Later:** evaluate Android USB and additional quality modes as separate tested milestones.

## Implementation decisions

| Question | Decision |
|---|---|
| Topology | The phone dials in. The desktop optionally listens on port 47391 and advertises `_framebird-rx._tcp`; off by default. iPhone keeps its own service, port and code path |
| Security | TLS 1.2+ with certificates on both sides, pinned after pairing with a compared six-digit code |
| Starting the camera | Only the phone's user can allow it. A desktop Start asks on the phone. The agreement ends with Stop on either side |
| Protocol | Still version 1. Added messages 18–22 (`Attach`, `AttachReply`, `PairReveal`, `PairConfirm`, `PhoneRequest`) and error 6; iPhones never see them |
| Back-pressure | At most 4 queued frames, and encoding pauses while the desktop is more than 400 ms behind |
| Background | Foreground service of type camera, exactly while the user's agreement lasts. Without it, leaving the app disconnects |
| Minimum version | Android 10 (API 29) in the build. Verified on Android 16 (API 36) only |
| Tuned out for now | White balance, separate lenses, 60 fps, 1440p, 4K, USB |

## Open decisions

- Supported devices: needs the device matrix on real phones, including Android 10.
- Signing key ownership and Play listing. The privacy policy at `framebird.sajadshafi.dev/privacy/` has to mention Android first.
- Receiver in the macOS app, once that app exists.
- Whether Android USB can be reliable across Windows and macOS.

## Related notes

- [[Framebird]] — product direction
- [[Feature 2]] — camera controls and quality
- Repository reference: `docs/architecture.md`, `docs/protocol.md`
