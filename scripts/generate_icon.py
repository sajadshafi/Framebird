"""Renders the Framebird app icons from one definition of the mark.

  desktop/windows/resources/framebird.ico          rounded tile, transparent corners
  ios/Framebird/Resources/Assets.xcassets/...png   full-bleed square (iOS applies its own mask)
  desktop/windows/packaging/Assets/*.png           MSIX tile and Store logos

The mark follows assets/brand/framebird-logo.svg: a dark tile holding a gradient
lens ring and a bright centre. Pure standard library: python scripts/generate_icon.py
"""

import struct
import zlib
from pathlib import Path

SIZES = (16, 24, 32, 48, 64, 128, 256)
MSIX_ASSETS = {"Square44x44Logo.png": 44, "Square150x150Logo.png": 150, "StoreLogo.png": 50}
SUPERSAMPLE = 4

TILE = (0x10, 0x1C, 0x26)
GRADIENT_START = (0x83, 0xF0, 0xD0)
GRADIENT_END = (0x39, 0xBD, 0xEB)
LENS = (0x17, 0x24, 0x2E)
HIGHLIGHT = (0xE7, 0xF5, 0xF4)


def lerp(a, b, t):
    return tuple(round(x + (y - x) * t) for x, y in zip(a, b))


def inside_rounded_square(x, y, radius):
    # Unit coordinates in [0, 1]; corner radius relative to the tile.
    cx = min(max(x, radius), 1 - radius)
    cy = min(max(y, radius), 1 - radius)
    return (x - cx) ** 2 + (y - cy) ** 2 <= radius ** 2


def shade(x, y, corner_radius=0.3):
    """Returns (r, g, b, a) for a point in unit coordinates."""
    if corner_radius and not inside_rounded_square(x, y, corner_radius):
        return (0, 0, 0, 0)

    d = ((x - 0.5) ** 2 + (y - 0.5) ** 2) ** 0.5
    gradient = lerp(GRADIENT_START, GRADIENT_END, min(max((x + y) / 2, 0), 1))
    if d <= 0.09:
        return (*gradient, 255)
    if d <= 0.19:
        return (*LENS, 255)
    if d <= 0.205:
        return (*HIGHLIGHT, 255)
    if 0.27 <= d <= 0.33:
        return (*gradient, 255)
    return (*TILE, 255)


def render(size, corner_radius=0.3):
    n = size * SUPERSAMPLE
    rows = []
    for py in range(size):
        row = bytearray([0])  # PNG filter type: none
        for px in range(size):
            acc = [0, 0, 0, 0]
            for sy in range(SUPERSAMPLE):
                for sx in range(SUPERSAMPLE):
                    r, g, b, a = shade((px * SUPERSAMPLE + sx + 0.5) / n, (py * SUPERSAMPLE + sy + 0.5) / n,
                                       corner_radius)
                    acc[0] += r * a
                    acc[1] += g * a
                    acc[2] += b * a
                    acc[3] += a
            samples = SUPERSAMPLE * SUPERSAMPLE
            alpha = acc[3] / samples
            if acc[3]:
                row += bytes((round(acc[0] / acc[3]), round(acc[1] / acc[3]), round(acc[2] / acc[3]), round(alpha)))
            else:
                row += bytes(4)
        rows.append(bytes(row))
    return png(size, b"".join(rows))


def png(size, raw):
    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))

    header = struct.pack(">IIBBBBB", size, size, 8, 6, 0, 0, 0)  # 8-bit RGBA
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header) + chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b"")


def ico(images):
    directory = struct.pack("<HHH", 0, 1, len(images))
    offset = 6 + 16 * len(images)
    entries, payload = b"", b""
    for size, data in images:
        dim = 0 if size >= 256 else size
        entries += struct.pack("<BBBBHHII", dim, dim, 0, 0, 1, 32, len(data), offset)
        payload += data
        offset += len(data)
    return directory + entries + payload


def main():
    root = Path(__file__).resolve().parent.parent

    windows_icon = root / "desktop" / "windows" / "resources" / "framebird.ico"
    windows_icon.write_bytes(ico([(size, render(size)) for size in SIZES]))
    print(f"wrote {windows_icon}")

    ios_icon = root / "ios" / "Framebird" / "Resources" / "Assets.xcassets" / "AppIcon.appiconset" / "icon-1024.png"
    ios_icon.parent.mkdir(parents=True, exist_ok=True)
    ios_icon.write_bytes(render(1024, corner_radius=0))
    print(f"wrote {ios_icon}")

    # Exact pixel sizes, because the package ships no resources.pri to pick scaled variants.
    msix_assets = root / "desktop" / "windows" / "packaging" / "Assets"
    msix_assets.mkdir(parents=True, exist_ok=True)
    for name, size in MSIX_ASSETS.items():
        (msix_assets / name).write_bytes(render(size))
    print(f"wrote {len(MSIX_ASSETS)} MSIX assets to {msix_assets}")


if __name__ == "__main__":
    main()
