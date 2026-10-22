# Wire protocol (version 1)

Every Framebird app speaks this protocol over one TCP stream. The iPhone listens on port **47390** and advertises the Bonjour service **`_framebird._tcp`**. Over USB, the desktop opens the same port through `usbmuxd`.

The reference implementations are `core/include/framebird/protocol/` (C++) and `ios/Framebird/Protocol/` (Swift). Change both, and this document, together.

## Encoding

- All integers are **big-endian**.
- `string` is a `u16` byte length followed by UTF-8 bytes (no terminator).
- `blob` is a `u32` byte length followed by raw bytes.
- `list<T>` is a `u8` count followed by that many `T`.
- `bool` is a `u8`: `0` or `1`.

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
   │ ◀───────────────────────── HelloAck ─ │   device name, cameras, presets
   │ ── StartStream(camera, quality) ───▶ │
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

## Messages

| Type | Name | Direction | Payload |
| --- | --- | --- | --- |
| 1 | `Hello` | D → P | `u16 protocol_version`, `string client_name`, `string client_id` |
| 2 | `HelloAck` | P → D | `u16 protocol_version`, `string device_name`, `string device_model`, `list<u8 camera>`, `list<u8 quality>` |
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

### Enumerations

| `camera` | | `quality` | | `codec` | | `thermal` | |
| --- | --- | --- | --- | --- | --- | --- | --- |
| 0 | back | 0 | auto | 1 | H.264 | 0 | nominal |
| 1 | front | 1 | 720p, 30 fps | | | 1 | fair |
| | | 2 | 1080p, 30 fps | | | 2 | serious |
| | | 3 | 1080p, 60 fps | | | 3 | critical |

**Error codes:** `0` unknown · `1` unsupported version · `2` camera unavailable · `3` permission denied · `4` busy · `5` thermal limit.

`auto` lets the phone choose. The desktop suggests 1080p30 on USB and 720p30 on Wi-Fi, and the phone may step down further under thermal or bandwidth pressure. It announces any change with a new `StreamFormat`.
