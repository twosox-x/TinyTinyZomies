#!/usr/bin/env python3
"""App icon from the logo (assets/ui/logo.png, pixel art: 61 x 22 native pixels at 10x).

Every size is drawn natively (no blurry downscale): a rounded dark night-city plate (purple-navy gradient, a blocky
skyline with a few lit windows, drawn in the same pixel size as the logo) and the logo at an integer pixel scale.
16 / 24 / 32 / 48 px use the logo's own red "Z" (the wordmark is unreadable that small).

    tools/icons/make_icons.py [OUT_DIR]       (default packaging/icons)
writes icon_1024.png, ttz.ico (16..256), ttz.icns (16..1024 incl. @2x), preview.png. Needs Pillow only.
"""
import os, random, struct, sys, io
from PIL import Image, ImageDraw, ImageFilter

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
OUT = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "packaging", "icons")
LOGO = Image.open(os.path.join(ROOT, "assets", "ui", "logo.png")).convert("RGBA")
NATIVE = LOGO.resize((LOGO.width // 10, LOGO.height // 10), Image.NEAREST)   # 61 x 22, exact (10 px blocks)
ZGLYPH = NATIVE.crop((4, 8, 15, 22))                                        # the red "Z" of ZOMBIES, with its outline

TOP, BOTTOM = (43, 36, 68), (16, 13, 26)               # night sky (the menu's dusk / night tone)
FAR, NEAR = (34, 29, 52), (22, 18, 32)                 # skyline layers
WINDOW, WINDOW2 = (240, 190, 96), (190, 140, 80)       # lit windows (the menu's warm window light)


def plate(size, cell):
    """rounded-square background: gradient + skyline in `cell`-px blocks"""
    img = Image.new("RGBA", (size, size), (0, 0, 0, 0))
    grad = Image.new("RGBA", (size, size))
    gd = ImageDraw.Draw(grad)
    for y in range(size):
        t = y / max(1, size - 1)
        gd.line([(0, y), (size, y)], fill=tuple(int(TOP[i] + (BOTTOM[i] - TOP[i]) * t) for i in range(3)) + (255,))
    # soft sickly-green glow behind the logo (the uranium / zombie accent), very subtle
    glow = Image.new("RGBA", (size, size), (0, 0, 0, 0))
    ImageDraw.Draw(glow).ellipse([size * 0.12, size * 0.22, size * 0.88, size * 0.70], fill=(150, 230, 80, 38))
    grad.alpha_composite(glow.filter(ImageFilter.GaussianBlur(size * 0.08)))
    if size >= 64:   # skyline: two layers of blocky buildings, a few lit windows
        rnd = random.Random(7)
        cols = size // cell + 1
        d = ImageDraw.Draw(grad)
        for layer, col, hmin, hmax in ((0, FAR, 0.22, 0.38), (1, NEAR, 0.10, 0.26)):
            x = 0
            while x < cols:
                w = rnd.randint(3, 7)
                h = int(size * rnd.uniform(hmin, hmax) / cell)
                x0, y0 = x * cell, size - h * cell
                d.rectangle([x0, y0, x0 + w * cell - 1, size], fill=col + (255,))
                if layer == 1:
                    for wy in range(y0 + cell, size - cell, cell * 2):
                        for wx in range(x0 + cell, x0 + (w - 1) * cell, cell * 2):
                            if rnd.random() < 0.22:
                                d.rectangle([wx, wy, wx + cell - 1, wy + cell - 1], fill=(WINDOW if rnd.random() < 0.7 else WINDOW2) + (255,))
                x += w + rnd.randint(0, 1)
    mask = Image.new("L", (size, size), 0)
    r = max(2, int(size * 0.19))
    ImageDraw.Draw(mask).rounded_rectangle([0, 0, size - 1, size - 1], radius=r, fill=255)
    img.paste(grad, (0, 0), mask)
    return img


def icon(size):
    if size < 64:   # small: the Z glyph, integer scale
        k = max(1, int(size * 0.86 / ZGLYPH.height))
        g = ZGLYPH.resize((ZGLYPH.width * k, ZGLYPH.height * k), Image.NEAREST)
        img = plate(size, k)
        img.alpha_composite(g, ((size - g.width) // 2, (size - g.height) // 2))
        return img
    k = max(1, int(size * 0.84 / NATIVE.width))
    g = NATIVE.resize((NATIVE.width * k, NATIVE.height * k), Image.NEAREST)
    img = plate(size, k)
    img.alpha_composite(g, ((size - g.width) // 2, int(size * 0.40 - g.height / 2)))
    return img


def write_icns(path, images):
    """Apple icns (PNG payload chunks), buildable on Linux (no iconutil)."""
    types = {16: [b"icp4"], 32: [b"icp5", b"ic11"], 64: [b"icp6", b"ic12"], 128: [b"ic07"], 256: [b"ic08", b"ic13"],
             512: [b"ic09", b"ic14"], 1024: [b"ic10"]}
    chunks = b""
    for size, ts in types.items():
        buf = io.BytesIO(); images[size].save(buf, "PNG"); data = buf.getvalue()
        for t in ts:
            chunks += t + struct.pack(">I", len(data) + 8) + data
    with open(path, "wb") as f:
        f.write(b"icns" + struct.pack(">I", len(chunks) + 8) + chunks)


def main():
    os.makedirs(OUT, exist_ok=True)
    sizes = [16, 24, 32, 48, 64, 128, 256, 512, 1024]
    imgs = {s: icon(s) for s in sizes}
    imgs[1024].save(os.path.join(OUT, "icon_1024.png"))
    # Windows .ico: every size drawn natively, PNG-compressed entries
    imgs[256].save(os.path.join(OUT, "ttz.ico"), format="ICO", sizes=[(s, s) for s in (16, 24, 32, 48, 64, 128, 256)],
                   append_images=[imgs[s] for s in (16, 24, 32, 48, 64, 128)])
    write_icns(os.path.join(OUT, "ttz.icns"), imgs)
    # review sheet: 1024 big + every size on light and dark backgrounds
    W = 1024 + 40 + 560
    sheet = Image.new("RGBA", (W, 1064), (236, 236, 232, 255))
    sheet.alpha_composite(imgs[1024], (20, 20))
    y = 20
    for bgc in ((236, 236, 232, 255), (32, 32, 36, 255)):
        ImageDraw.Draw(sheet).rectangle([1064, y - 10, W - 10, y + 500], fill=bgc)
        x, yy = 1080, y
        for s in (256, 128, 64, 48, 32, 24, 16):
            if x + s > W - 20: x, yy = 1080, yy + 270
            sheet.alpha_composite(imgs[s], (x, yy)); x += s + 16
        y += 520
    sheet.save(os.path.join(OUT, "preview.png"))
    print("icons ->", OUT)


if __name__ == "__main__":
    main()
