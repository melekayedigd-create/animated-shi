#!/usr/bin/env python3
"""Image -> .gdbp pixel blueprint (the starting point Claude uses).

Usage:
  python3 img2gdbp.py picture.png out.gdbp --width 20 --colors 8 --name "My art"

--width   width of the build in blocks
--px      size of one pixel in blocks (default 0.25 = a quarter block)
--colors  how many colors to keep (each one becomes one color channel)
--layer   z layer for the art (B5..B1, T1..T4), default B2
--ref     embed a small copy of the image as a see-through guide in the preview
"""
import argparse, base64, io, json, string
from PIL import Image


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("image")
    ap.add_argument("out")
    ap.add_argument("--width", type=float, default=16)
    ap.add_argument("--px", type=float, default=0.25)
    ap.add_argument("--colors", type=int, default=8)
    ap.add_argument("--name", default="Pixel art")
    ap.add_argument("--layer", default="B2")
    ap.add_argument("--alpha", type=int, default=128, help="pixels more transparent than this are skipped")
    ap.add_argument("--ref", action="store_true")
    a = ap.parse_args()

    img = Image.open(a.image).convert("RGBA")
    cols = max(1, round(a.width / a.px))
    rows = max(1, round(img.height * cols / img.width))
    small = img.resize((cols, rows), Image.LANCZOS)

    rgb = small.convert("RGB").quantize(colors=min(a.colors, 52), method=Image.Quantize.MEDIANCUT)
    pal = rgb.getpalette()
    alpha = small.getchannel("A")
    chars = string.ascii_letters

    used = {}
    lines = []
    for y in range(rows):
        line = []
        for x in range(cols):
            if alpha.getpixel((x, y)) < a.alpha:
                line.append(".")
                continue
            i = rgb.getpixel((x, y))
            used[i] = True
            line.append(chars[i])
        lines.append("".join(line))

    colors, palmap = {}, {}
    for i in sorted(used):
        r, g, b = pal[i * 3:i * 3 + 3]
        key = f"p{i}"
        colors[key] = {"rgb": f"#{r:02X}{g:02X}{b:02X}"}
        palmap[chars[i]] = key

    bp = {
        "format": "GDBP", "version": 1, "name": a.name,
        "notes": f"{cols}x{rows} pixels, {len(colors)} colors",
        "colors": colors,
        "variation": {"default": 0},
        "parts": [{
            "name": "art", "layer": a.layer, "vary": False,
            "items": [{"t": "pixels", "x": 0, "y": 0, "px": a.px, "rows": lines, "pal": palmap}],
        }],
    }
    if a.ref:
        thumb = img.copy()
        thumb.thumbnail((256, 256))
        buf = io.BytesIO()
        thumb.save(buf, "PNG")
        bp["reference"] = {
            "png": base64.b64encode(buf.getvalue()).decode(),
            "x": 0, "y": 0, "w": cols * a.px, "h": rows * a.px, "opacity": 0.35,
        }
    with open(a.out, "w") as f:
        json.dump(bp, f, indent=1)
    print(f"{a.out}: {cols}x{rows} pixels, {len(colors)} colors")


if __name__ == "__main__":
    main()
