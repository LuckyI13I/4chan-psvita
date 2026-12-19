"""Make LiveArea images that the Vita accepts: 8-bit palette PNG, no alpha."""

import os
import struct
import zlib

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, "assets", "sce_sys")


def chunk(tag, data):
    crc = zlib.crc32(tag + data) & 0xFFFFFFFF
    return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", crc)


def write_png(path, width, height, pixels, palette):
    """pixels: bytes, one palette index per pixel, no filter bytes."""
    assert len(pixels) == width * height
    pal = bytes(palette)
    pal += b"\x00" * (768 - len(pal))

    raw = b"".join(
        b"\x00" + pixels[y * width:(y + 1) * width] for y in range(height)
    )

    data = b"\x89PNG\r\n\x1a\n"
    data += chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 3, 0, 0, 0))
    data += chunk(b"PLTE", pal)
    data += chunk(b"IDAT", zlib.compress(raw, 9))
    data += chunk(b"IEND", b"")

    with open(path, "wb") as f:
        f.write(data)


def make(width, height, top, bottom):
    """Vertical gradient with a 256 colour palette."""
    palette = []
    for i in range(256):
        t = i / 255.0
        palette += [
            int(top[0] + (bottom[0] - top[0]) * t),
            int(top[1] + (bottom[1] - top[1]) * t),
            int(top[2] + (bottom[2] - top[2]) * t),
        ]

    pixels = bytearray()
    for y in range(height):
        base = y * 255 // max(1, height - 1)
        for x in range(width):
            shade = base
            if (x + y) % 97 == 0:
                shade = min(255, shade + 6)
            pixels.append(shade)
    return bytes(pixels), palette


def main():
    os.makedirs(os.path.join(OUT, "livearea", "contents"), exist_ok=True)

    jobs = [
        ("pic0.png", 960, 544, (10, 14, 22), (32, 44, 66)),
        ("livearea/contents/bg0.png", 840, 500, (10, 14, 22), (30, 40, 60)),
        ("livearea/contents/startup.png", 280, 158, (24, 34, 52), (60, 84, 120)),
    ]
    for name, w, h, top, bottom in jobs:
        pixels, palette = make(w, h, top, bottom)
        write_png(os.path.join(OUT, name), w, h, pixels, palette)
        print("wrote", name, w, "x", h)

    template = (
        '<?xml version="1.0" encoding="utf-8"?>\n'
        '<livearea style="a1" format-ver="01.00" content-rev="1">\n'
        "  <livearea-background>\n"
        "    <image>bg0.png</image>\n"
        "  </livearea-background>\n"
        "  <gate>\n"
        "    <startup-image>startup.png</startup-image>\n"
        "  </gate>\n"
        "</livearea>\n"
    )
    with open(os.path.join(OUT, "livearea", "contents", "template.xml"), "w") as f:
        f.write(template)
    print("wrote template.xml")


if __name__ == "__main__":
    main()
