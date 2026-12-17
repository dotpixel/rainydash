"""Draws the rainydash application icon and writes src/rainydash.ico.

The icon is a miniature widget panel: a dark square tile with the accent
corner brackets and three segmented meters. Every size is drawn on its own
pixel grid (see SPECS) instead of being scaled down from the largest one, so
the small sizes stay sharp.

Needs Python with numpy and Pillow. Only for redrawing the icon: the build
uses the committed .ico.

    python tools/make_icon.py                     # rewrite src/rainydash.ico
    python tools/make_icon.py --preview out.png   # also save a contact sheet
"""
import argparse
import io
import struct
from pathlib import Path

import numpy as np
from PIL import Image

ACCENT = (255, 176, 87)       # the default theme accent, as flat as the widgets draw it
WHITE = (255, 255, 255)
TILE_TOP = (38, 38, 41)       # neutral gray: sits on any wallpaper or taskbar color
TILE_BOTTOM = (22, 22, 24)

LEVELS = (5, 3, 4)  # lit segments per meter, top to bottom, out of SEGMENTS
SEGMENTS = 5

# Per-size layout in pixels.
#   margin              tile inset from the canvas edge
#   arm, thick          corner brackets, drawn on the corners of the tile: arm length, thickness
#   x0, y0              top left corner of the meters
#   bar, gap            meter height and spacing
#   seg, sgap           segment width and spacing; seg = 0 draws solid bars of `lengths`
#   dim                 opacity of the unlit part (0 = not drawn)
#   rim                 opacity of the border of the tile
SPECS = {
    16: dict(margin=0, arm=4, thick=1, x0=3, y0=3, bar=2, gap=2,
             seg=0, lengths=(10, 6, 8), dim=0.13, rim=0.22),
    20: dict(margin=0, arm=5, thick=1, x0=4, y0=5, bar=2, gap=2,
             seg=0, lengths=(12, 7, 10), dim=0.13, rim=0.22),
    24: dict(margin=0, arm=6, thick=1, x0=4, y0=4, bar=4, gap=2,
             seg=0, lengths=(16, 10, 13), dim=0.13, rim=0.2),
    32: dict(margin=1, arm=7, thick=2, x0=7, y0=7, bar=4, gap=3,
             seg=3, sgap=1, dim=0.13, rim=0.2),
    40: dict(margin=1, arm=8, thick=2, x0=11, y0=11, bar=4, gap=3,
             seg=3, sgap=1, dim=0.13, rim=0.18),
    48: dict(margin=2, arm=9, thick=2, x0=12, y0=12, bar=6, gap=3,
             seg=4, sgap=1, dim=0.13, rim=0.18),
    64: dict(margin=3, arm=12, thick=3, x0=16, y0=16, bar=8, gap=4,
             seg=5, sgap=2, dim=0.13, rim=0.16),
    256: dict(margin=12, arm=44, thick=10, x0=62, y0=66, bar=32, gap=14,
              seg=20, sgap=8, dim=0.13, rim=0.16),
}


class Canvas:
    """Antialiased RGBA canvas addressed in pixels, drawn from signed distance fields."""

    def __init__(self, size, supersample=4):
        self.size, self.ss = size, supersample
        n = size * supersample
        c = (np.arange(n) + 0.5) / supersample
        self.X, self.Y = np.meshgrid(c, c)
        self.rgb = np.zeros((n, n, 3))
        self.a = np.zeros((n, n))

    def coverage(self, distance):
        return np.clip(0.5 - distance * self.ss, 0, 1)

    def rect(self, x0, y0, x1, y1, radius=0.0):
        cx, cy, hx, hy = (x0 + x1) / 2, (y0 + y1) / 2, (x1 - x0) / 2, (y1 - y0) / 2
        qx, qy = np.abs(self.X - cx) - hx + radius, np.abs(self.Y - cy) - hy + radius
        return np.hypot(np.maximum(qx, 0), np.maximum(qy, 0)) + np.minimum(np.maximum(qx, qy), 0) - radius

    def gradient(self, top, bottom, y0, y1):
        t = np.clip((self.Y - y0) / (y1 - y0), 0, 1)[..., None]
        return np.asarray(top, float) * (1 - t) + np.asarray(bottom, float) * t

    def paint(self, mask, color, alpha=1.0):
        color = np.asarray(color, float)
        src = mask * alpha
        out = src + self.a * (1 - src)
        mixed = color * src[..., None] + self.rgb * (self.a * (1 - src))[..., None]
        self.rgb = np.where(out[..., None] > 1e-9, mixed / np.maximum(out, 1e-9)[..., None], 0)
        self.a = out

    def image(self):
        s, k = self.size, self.ss
        premultiplied = (self.rgb * self.a[..., None]).reshape(s, k, s, k, 3).mean(axis=(1, 3))
        a = self.a.reshape(s, k, s, k).mean(axis=(1, 3))
        rgb = np.where(a[..., None] > 1e-9, premultiplied / np.maximum(a, 1e-9)[..., None], 0)
        return Image.fromarray(np.dstack([rgb, a * 255]).round().clip(0, 255).astype(np.uint8), "RGBA")


def draw(size):
    p = SPECS[size]
    c = Canvas(size)

    # Tile: a square panel with a thin border, like the widgets.
    lo, hi = p["margin"], size - p["margin"]
    tile = c.rect(lo, lo, hi, hi)
    inside = c.coverage(tile)
    c.paint(inside, c.gradient(TILE_TOP, TILE_BOTTOM, 0, size))
    border = max(1, round(size / 128))
    c.paint(inside - c.coverage(tile + border), WHITE, p["rim"])

    # Corner brackets on the corners of the tile.
    arm, th = p["arm"], p["thick"]
    for x, y, sx, sy in ((lo, lo, 1, 1), (hi, lo, -1, 1), (lo, hi, 1, -1), (hi, hi, -1, -1)):
        horizontal = c.rect(min(x, x + sx * arm), min(y, y + sy * th), max(x, x + sx * arm), max(y, y + sy * th))
        vertical = c.rect(min(x, x + sx * th), min(y, y + sy * arm), max(x, x + sx * th), max(y, y + sy * arm))
        c.paint(c.coverage(np.minimum(horizontal, vertical)), ACCENT)

    # Meters, lit from the left.
    left = p["x0"]
    full = max(p["lengths"]) if not p["seg"] else SEGMENTS * p["seg"] + (SEGMENTS - 1) * p["sgap"]
    for i, level in enumerate(LEVELS):
        y = p["y0"] + i * (p["bar"] + p["gap"])
        if not p["seg"]:
            length = p["lengths"][i]
            c.paint(c.coverage(c.rect(left, y, left + length, y + p["bar"])), ACCENT)
            if p["dim"] and length < full:
                c.paint(c.coverage(c.rect(left + length, y, left + full, y + p["bar"])), WHITE, p["dim"])
            continue
        for s in range(SEGMENTS):
            x = left + s * (p["seg"] + p["sgap"])
            mask = c.coverage(c.rect(x, y, x + p["seg"], y + p["bar"]))
            if s < level:
                c.paint(mask, ACCENT)
            elif p["dim"]:
                c.paint(mask, WHITE, p["dim"])
    return c.image()


def ico_entry(image):
    """One icon image: PNG for 256 px, a 32-bit DIB with an AND mask for the rest."""
    size = image.width
    if size >= 256:
        buffer = io.BytesIO()
        image.save(buffer, "PNG", optimize=True)
        return buffer.getvalue()
    rgba = np.asarray(image)[::-1]  # DIBs are stored bottom-up
    xor = rgba[..., [2, 1, 0, 3]].tobytes()
    row = ((size + 31) // 32) * 4
    mask = np.zeros((size, row * 8), dtype=np.uint8)
    mask[:, :size] = rgba[..., 3] == 0
    header = struct.pack("<IiiHHIIiiII", 40, size, size * 2, 1, 32, 0, len(xor) + size * row, 0, 0, 0, 0)
    return header + xor + np.packbits(mask, axis=1).tobytes()


def write_ico(path, images):
    entries = [ico_entry(im) for im in images]
    offset = 6 + 16 * len(images)
    out = struct.pack("<HHH", 0, 1, len(images))
    for im, data in zip(images, entries):
        out += struct.pack("<BBBBHHII", im.width % 256, im.height % 256, 0, 0, 1, 32, len(data), offset)
        offset += len(data)
    Path(path).write_bytes(out + b"".join(entries))


def contact_sheet(path, images):
    """Every size at 1:1 and the small ones enlarged, on a dark and a light background."""
    pad, zoom = 16, 8
    small = [im for im in images if im.width <= 48]
    row = sum(im.width for im in images) + pad * (len(images) + 1)
    row = max(row, sum(im.width * zoom for im in small[:4]) + pad * 5)
    big = images[-1].height
    zoomed = max(im.height for im in small) * zoom
    height = big + zoomed * 2 + pad * 4
    sheet = Image.new("RGBA", (row * 2, height))
    for column, background in enumerate(((32, 32, 32, 255), (243, 243, 243, 255))):
        sheet.paste(Image.new("RGBA", (row, height), background), (column * row, 0))
        x = column * row + pad
        for im in reversed(images):
            sheet.alpha_composite(im, (x, pad + (big - im.height) // 2))
            x += im.width + pad
        for line, group in enumerate((small[:4], small[4:])):
            x = column * row + pad
            for im in group:
                enlarged = im.resize((im.width * zoom, im.height * zoom), Image.NEAREST)
                sheet.alpha_composite(enlarged, (x, big + pad * 2 + line * (zoomed + pad)))
                x += enlarged.width + pad
    sheet.convert("RGB").save(path)


def main():
    root = Path(__file__).resolve().parent.parent
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--out", default=root / "src" / "rainydash.ico", help="icon file to write")
    parser.add_argument("--preview", help="also write a PNG contact sheet of every size")
    args = parser.parse_args()

    images = [draw(size) for size in sorted(SPECS)]
    write_ico(args.out, images)
    print(f"{args.out}: {', '.join(str(im.width) for im in images)} px")
    if args.preview:
        contact_sheet(args.preview, images)


if __name__ == "__main__":
    main()
