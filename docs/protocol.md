# Wire protocol (version 1)

Every Framebird app speaks this protocol over one TCP stream. The iPhone listens on port **47390** and advertises the Bonjour service **`_framebird._tcp`**. Over USB, the desktop opens the same port through `usbmuxd`.

The reference implementations are `core/include/framebird/protocol/` (C++) and `ios/Framebird/Protocol/` (Swift). Change both, and this document, together.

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

- The desktop sends `Ping` every second. If nothing at all is received for **5 seconds**, the link is considered lost and the desktop reconnects.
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
| 16 | `SetControl` | D → P | `u8 camera`, `control_value` |
| 17 | `CameraState` | P → D | `u8 camera`, `list<control_value>` |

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

**Error codes:** `0` unknown · `1` unsupported version · `2` camera unavailable · `3` permission denied · `4` busy · `5` thermal limit.

`auto` lets the phone choose. The desktop suggests 1080p30 on USB and 720p30 on Wi-Fi, and the phone may step down further under thermal or bandwidth pressure. It announces any change with a new `StreamFormat`. Presets remain for phones that predate `SetVideoMode`.
