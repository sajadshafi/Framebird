# Wire protocol (version 1)

Every Framebird app speaks this protocol over one TCP stream. Who opens that stream depends on the phone:

| Phone | Listens | Service | Port | Transport |
| --- | --- | --- | --- | --- |
| iPhone | the phone | `_framebird._tcp` | 47390 | plain TCP over Wi-Fi, or through `usbmuxd` over USB |
| Android | the desktop | `_framebird-rx._tcp` | 47391 | mutual TLS over Wi-Fi or a USB cable, see [Receiver connections](#receiver-connections) |

Once connected, both are the same: the desktop sends `Hello` and runs the session. "Desktop" and "phone" below never depend on who dialled.

The reference implementations are `core/include/framebird/protocol/` (C++), `ios/Framebird/Protocol/` (Swift) and `android/core/` (Kotlin). Change them, and this document, together. `docs/golden/messages.txt` holds the exact bytes of one or more examples per message; the C++ and Kotlin tests check against it. Regenerate it with `FRAMEBIRD_WRITE_GOLDEN=1` and the core tests, and review the difference: a changed line is a protocol change.

## Encoding

- All integers are **big-endian**.
- `string` is a `u16` byte length followed by UTF-8 bytes (no terminator).
- `blob` is a `u32` byte length followed by raw bytes.
- `list<T>` is a `u8` count followed by that many `T`.
- `bool` is a `u8`: `0` or `1`.
- `i32` is a two's-complement 32-bit integer.

Fields may be appended to the end of a payload. A receiver ignores bytes after the fields it knows, and treats missing trailing fields as absent.

## Packet framing

Each message is a 12-byte header followed by `length` payload bytes.

| Offset | Size | Field | Value |
| --- | --- | --- | --- |
| 0 | 4 | magic | `0x46425244` (`"FBRD"`) |
| 4 | 1 | version | `1` |
| 5 | 1 | type | message type below |
| 6 | 2 | reserved | `0` |
| 8 | 4 | length | payload length, at most 8 MiB |

A receiver closes the connection on a bad magic, an unsupported version or an oversize length. Unknown message types are skipped, which lets either side add optional messages without breaking older peers.

## Session flow

```
desktop                                  iPhone
   │ ── Hello ──────────────────────────▶ │
   │ ◀───────────────────────── HelloAck ─ │   device name, cameras, presets, capabilities
   │ ── SetVideoMode, SetControl… ──────▶ │   remembered choices, before capture starts
   │ ── StartStream(camera, quality) ───▶ │
   │ ◀────────────────────── CameraState ─ │   the camera's adjustments
   │ ◀───────────────────── StreamFormat ─ │   SPS/PPS, size, fps
   │ ◀─────────────────────── VideoFrame ─ │   repeated, first one is a keyframe
   │ ── Ping ───────────────────────────▶ │   every second, both directions answer
   │ ◀───────────────────────────── Pong ─ │
   │ ── StopStream ─────────────────────▶ │
   │ ── Bye ────────────────────────────▶ │
```

- The desktop sends `Ping` every second. If nothing at all is received for **5 seconds**, the link is considered lost and the side that dialled reconnects.
- `Pong` is sent in order with everything else, after what arrived before the `Ping` has been handled. The Android app uses this to measure how far behind the desktop is: it pings while sending video, and stops encoding while an answer is more than 400 ms late.
- The phone sends a new `StreamFormat` before the first frame of any change in camera, size or frame rate. The first `VideoFrame` after a `StreamFormat` is always a keyframe.
- The phone serves one desktop at a time. A second `Hello` while busy gets `Error(Busy)`.
- Once the phone has received a `SetVideoMode` on a connection, it uses that mode and ignores `quality` in `StartStream` and `SetQuality`. A desktop sends `SetVideoMode` only to phones whose `HelloAck` carries capabilities; for older phones it falls back to the closest preset.
- `SetVideoMode`, `SetCamera` and `SetControl` may arrive while streaming. Adjustments apply live; a new mode, orientation or camera restarts capture once, even when several of them arrive together.
- The phone sends `CameraState` when capture starts and after each `SetControl`, never periodically.

## Messages

| Type | Name | Direction | Payload |
| --- | --- | --- | --- |
| 1 | `Hello` | D → P | `u16 protocol_version`, `string client_name`, `string client_id` |
| 2 | `HelloAck` | P → D | `u16 protocol_version`, `string device_name`, `string device_model`, `list<u8 camera>`, `list<u8 quality>`, `list<capabilities>`, `string app_version` (both appended; absent from older phones) |
| 3 | `StartStream` | D → P | `u8 camera`, `u8 quality` |
| 4 | `StopStream` | D → P | *(empty)* |
| 5 | `StreamFormat` | P → D | `u8 codec`, `u16 width`, `u16 height`, `u16 fps`, `blob sps`, `blob pps` |
| 6 | `VideoFrame` | P → D | `u64 pts_us`, `u8 flags` (bit 0 = keyframe), remaining bytes = H.264 access unit in AVCC form (4-byte NAL lengths) |
| 7 | `RequestKeyframe` | D → P | *(empty)* |
| 8 | `SetCamera` | D → P | `u8 camera` |
| 9 | `SetQuality` | D → P | `u8 quality` |
| 10 | `Ping` | either | `u64 nonce`, `u64 sent_us` |
| 11 | `Pong` | either | echoes the `Ping` payload |
| 12 | `DeviceStatus` | P → D | `u8 battery_percent` (255 = unknown), `bool charging`, `u8 thermal` |
| 13 | `Error` | either | `u16 code`, `string message` |
| 14 | `Bye` | either | `string reason` |
| 15 | `SetVideoMode` | D → P | `u16 width`, `u16 height`, `u16 fps`, `u8 orientation`, `bool adaptive` |
| 16 | `SetControl` | D → P; also P → D on receiver connections | `u8 camera`, `control_value` |
| 17 | `CameraState` | P → D | `u8 camera`, `list<control_value>` |
| 18 | `Attach` | P → D | `u16 protocol_version`, `string platform`, `string device_name`, `string device_model`, `string app_version`, `bool pair`, `blob commitment` |
| 19 | `AttachReply` | D → P | `u8 status`, `string computer_name`, `blob nonce` |
| 20 | `PairReveal` | P → D | `blob nonce` |
| 21 | `PairConfirm` | P → D | `bool matches` |
| 22 | `PhoneRequest` | P → D | `u8 fields`, `bool streaming`, `u8 camera`, `u16 height`, `u16 fps`, `u8 orientation` |

Messages 18–22 are used on receiver connections only. An iPhone never sends or receives them.

### Capabilities

What each camera offers, so the desktop shows only choices and controls that work.

- `capabilities`: `u8 camera`, `list<mode>`, `list<control_range>`
- `mode`: `u16 width`, `u16 height`, `u16 max_fps`. Landscape sizes the camera captures, with the highest frame rate at that size.
- `control_range`: `u8 control`, `u8 flags`, `i32 min`, `i32 max`, `i32 step`, `i32 default`. Flag `0x01`: can be left automatic. Flag `0x02` (zoom only): part of the range switches lenses (optical). Flag `0x04`: the range is logarithmic (exposure time), so a slider should step by ratios. A control the camera can't adjust is left out.
- `control_value`: `u8 control`, `bool automatic`, `i32 value`. With `automatic` set, the phone decides and `value` is ignored when setting; in `CameraState` it reports what the camera chose at that moment.

`SetVideoMode` sizes are landscape; with `orientation` portrait the phone rotates them (1920 × 1080 becomes 1080 × 1920). `adaptive` is set when the user left resolution or frame rate on Auto: the phone may then step down under heat. It steps down any mode when the thermal state is critical. Either way the next `StreamFormat` announces it, and the desktop tells the user.

Adjustments belong to a camera: the phone keeps them per camera and applies them whenever that camera is active, so switching cameras doesn't carry the rear camera's manual focus to the front one.

### Enumerations

| `camera` | | `quality` | | `codec` | | `thermal` | | `orientation` | |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| 0 | back | 0 | auto | 1 | H.264 | 0 | nominal | 0 | landscape |
| 1 | front | 1 | 720p, 30 fps | | | 1 | fair | 1 | portrait |
| | | 2 | 1080p, 30 fps | | | 2 | serious | | |
| | | 3 | 1080p, 60 fps | | | 3 | critical | | |

| `control` | Name | `value` unit |
| --- | --- | --- |
| 0 | brightness | phone-defined, 0–100 (not offered by the iPhone app: iPhone cameras have no separate brightness control) |
| 1 | ISO | ISO sensitivity |
| 2 | exposure compensation | hundredths of an EV, relative to automatic exposure |
| 3 | white balance | colour temperature in Kelvin |
| 4 | focus | lens position in percent, 0 = nearest |
| 5 | zoom | hundredths of the zoom factor, 100 = 1× |
| 6 | light | level, 0 = off, up to the range's `max` |
| 7 | exposure time | microseconds; capped at the frame time |
| 8 | tint | white-balance tint, negative = green, positive = magenta; applies while white balance is manual |
| 9 | mirror | 1 = mirrored left-right |
| 10 | flip | 1 = upside down |

On the iPhone, exposure time and ISO are one custom exposure: while either is manual, the other holds the value automatic exposure last chose, and exposure compensation has no effect. Mirror and flip are applied by the capture connection, so they cost nothing.

**Error codes:** `0` unknown · `1` unsupported version · `2` camera unavailable · `3` permission denied · `4` busy · `5` thermal limit · `6` needs confirmation (the phone's user hasn't allowed the camera to start; receiver connections only).

`auto` lets the phone choose. The desktop suggests 1080p30 on USB and 720p30 on Wi-Fi, and the phone may step down further under thermal or bandwidth pressure. It announces any change with a new `StreamFormat`. Presets remain for phones that predate `SetVideoMode`.

## Receiver connections

Android phones dial in to the desktop. The desktop listens unless the user turns off ⋯ → **Android phones** → **Let Android phones connect**; then no port is open and nothing is advertised. iPhone discovery and connections are the same either way.

### Discovery

DNS-SD service `_framebird-rx._tcp` in `local.`, instance name = the computer's name. It is a separate type from the iPhone's `_framebird._tcp`, so older desktops never mistake a computer for a phone. The SRV record carries the port: **47391**, or a free one if that is taken.

| TXT key | Value |
| --- | --- |
| `txtvers` | `1`. Ignore the service if it's anything else |
| `pv` | protocol version. The phone lists a computer with another version as needing an update and doesn't connect |
| `id` | first 16 bytes of the certificate fingerprint, as 32 lowercase hex digits. Recognises a paired computer after its address changed |
| `os` | `windows` or `macos`, informational |

Unknown keys are ignored. If two computers have the same name, DNS-SD renames one ("PC (2)"); one computer seen on several interfaces is merged by `id`. All of this is unauthenticated and only helps to choose: identity is proven by the certificate. The user can also type the address the desktop shows.

### USB cable

Android offers no public way to talk over the cable except its debugging bridge, adb, so the phone needs **USB debugging** on and its user's one-time permission for the computer. While the receiver runs, the desktop asks the adb server on `127.0.0.1:5037` every 2 seconds for phones on a cable and sets `reverse:forward:tcp:47391;tcp:<receiver port>` on each. The phone then reaches the receiver at its own `127.0.0.1:47391`. If no adb server runs, the Windows app starts the one it ships with, and stops it again on exit.

Nothing announces the cable, so the phone, while its app is open and USB debugging is on, tries that port every 2 seconds. A completed TLS handshake means a computer is there, and tells which one. From there it is an ordinary receiver connection, encryption included. The desktop marks connections from its own loopback address as USB. The phone connects by itself, prefers the cable to the network, and still waits for Start before sending video.

### Encryption and identity

- TLS 1.2 with ECDHE-ECDSA and AES-GCM, always with certificates from **both** sides. No session resumption. A desktop may offer TLS 1.3 as well; the Windows app doesn't yet.
- Each side makes a P-256 key once and a self-signed certificate for it. Its identity (*fingerprint*) is the SHA-256 of the certificate's DER bytes. Names and dates in the certificate mean nothing.
- From the first connection on, the phone accepts only that exact fingerprint for that computer, and checks it during the handshake, before sending anything. The desktop accepts any phone, or only paired ones if its user turned on **Ask before a new phone connects**; it checks that before answering `Attach`.
- Keys can't be exported: they live in the Windows key store (CNG) and Android's key store.

### Attach

The phone speaks first, within 5 seconds of the TLS handshake. Until the desktop accepts, packets above 4 KiB end the connection.

```
phone                                       desktop
  │ ── Attach(pair = false) ─────────────────▶ │
  │ ◀──────────────── AttachReply(accepted) ── │
  │ ◀──────────────────────────────── Hello ── │   from here the session flow above
```

`AttachReply.status`: `0` accepted · `1` pairing, with the desktop's nonce · `2` not paired · `3` busy (another phone streams or is pairing) · `4` unsupported version · `5` declined. After a refusal the phone hangs up.

A phone that dials again replaces its earlier connection.

### Pairing

Only when the desktop's user turned on **Ask before a new phone connects** (off by default). The desktop then answers an unknown phone's `Attach(pair = false)` with *not paired*, and the phone dials the same computer again to pair:

```
phone                                       desktop
  │ ── Attach(pair = true, commitment) ──────▶ │
  │ ◀─────── AttachReply(pairing, nonce_d) ─── │
  │ ── PairReveal(nonce_p) ──────────────────▶ │   checks the commitment
  │        both show the same six digits       │
  │ ── PairConfirm(matches) ─────────────────▶ │   and the computer's user agrees
  │ ◀──────────────── AttachReply(accepted) ── │
```

- Nonces are 32 random bytes. `commitment = SHA-256("framebird-commit-v1" ‖ nonce_p)`.
- `code = first 4 bytes, big-endian, of SHA-256("framebird-pair-v1" ‖ fingerprint_d ‖ fingerprint_p ‖ nonce_d ‖ nonce_p) mod 1 000 000`, shown with six digits.
- Both users must agree, in either order, within 90 seconds. The phone rejects an `accepted` that arrives before its own user agreed.
- One pairing at a time, and none for 5 seconds after a failed one.

Someone in the middle has different fingerprints on each side, so the codes differ. The commitment stops them from trying nonces until the codes match: each attempt is one guess in a million, and needs both users to press "match".

### Who may start the camera

The desktop runs the session, but its word alone never starts an Android camera:

- `StartStream` without the phone user's agreement gets `Error(NeedsConfirmation)` and a question on the phone.
- Agreeing or pressing Start sends `PhoneRequest(streaming = true)`; the desktop answers with its usual `SetVideoMode` and `StartStream`.
- The agreement lasts until either side stops or the user disconnects. It survives reconnects, so a Wi-Fi drop doesn't need the phone in hand. The phone shows a notification with Stop for all of that time.

`PhoneRequest.fields` says which values are set: `0x01` streaming, `0x02` camera, `0x04` height, fps and orientation. Height or fps `0` means Auto. The desktop applies them as if its own user had chosen them. A `SetControl` from the phone tells the desktop about an adjustment made there.

### What this protects, and what it doesn't

Assessed for a hostile device on the same network:

| Threat | Outcome |
| --- | --- |
| Reading or changing video or commands | Prevented by TLS |
| Posing as a computer the phone already knows (spoofed mDNS, ARP or DNS) | Prevented: wrong fingerprint, nothing is sent |
| Posing as a computer the first time a phone connects | **Possible by default**: the phone's user chooses by name only. Prevented by comparing codes when the desktop asks |
| Sending video to the desktop as an unknown phone | **Possible by default** while no other phone streams: someone on the same network could show a picture in Framebird, and in apps using its camera. Refused with *not paired* when the desktop asks. It never gives access to the computer or to a phone's camera |
| Another app on the phone posing as the computer on the cable | Possible with USB debugging on; it gets the phone's name, and video only if the user presses Start |
| Interception during pairing | Codes differ. Relies on the users actually comparing them |
| Making pairing questions pop up | Possible while the desktop asks, one at a time with a 5 s pause; the default answer is "Don't pair" |
| Seeing that a computer runs Framebird, its name and `id` | Possible while phones may connect: mDNS is public by design |
| Blocking or flooding the connection | Possible, as with any local service. At most 4 connections may be unauthenticated at once |
| Someone using an unlocked paired phone or computer | Out of scope; Forget on either side ends the pairing |

**The iPhone's Wi-Fi link has none of this.** It is plain TCP without pairing, as before: anyone on the same network can read it or connect to a waiting iPhone. USB is not affected. Moving the iPhone app to receiver connections would close that gap; see the [roadmap](roadmap.md).
