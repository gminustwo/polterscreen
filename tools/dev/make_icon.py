"""Generates the program's icon (requires Pillow): native/runtime/win/polterscreen.ico (the exe and its window),
tools/package/polterscreen.png (the AppImage and the macOS app) and the Android launcher icon
(native/android/app/src/main/res/mipmap-xxxhdpi/ic_launcher.png).

A ghost, a plain sheet with two eyes and a mouth, caught in a flashlight's beam on a badge the color of night: the beam and the
ghost are the only light shapes, so it reads at 16 pixels. Transparent around it. Run from the repository root:
python tools/dev/make_icon.py [--preview <png>]
"""
import math
import os
import sys

from PIL import Image, ImageChops, ImageDraw, ImageFilter

SIZE = 1024  # drawn large, then downsampled for clean edges


def lerp(a, b, t):
    return tuple(int(round(x + (y - x) * t)) for x, y in zip(a, b))


def gradient(size, top, bottom):
    """A vertical gradient, light at the top, as RGBA."""
    img = Image.new('RGBA', (size, size))
    d = ImageDraw.Draw(img)
    for y in range(size):
        d.line([(0, y), (size, y)], fill=lerp(top, bottom, y / (size - 1)) + (255,))
    return img


def draw():
    img = Image.new('RGBA', (SIZE, SIZE), (0, 0, 0, 0))
    badge = Image.new('L', (SIZE, SIZE), 0)
    ImageDraw.Draw(badge).rounded_rectangle([44, 44, SIZE - 44, SIZE - 44], 210, fill=255)
    rim = Image.new('L', (SIZE, SIZE), 0)
    ImageDraw.Draw(rim).rounded_rectangle([16, 16, SIZE - 16, SIZE - 16], 236, fill=255)
    img.paste((150, 128, 236, 255), (0, 0), rim)
    night = gradient(SIZE, (58, 40, 124), (16, 12, 44))

    # the beam, from the lower left, widening to the upper right
    beam = Image.new('RGBA', (SIZE, SIZE), (0, 0, 0, 0))
    bd = ImageDraw.Draw(beam)
    ox, oy, aim = 150.0, 900.0, math.radians(52)
    for spread, fill in ((27, (255, 214, 92, 120)), (20, (255, 226, 120, 150)), (12, (255, 240, 170, 130))):
        r = math.radians(spread)
        pts = [(ox, oy)] + [(ox + 1500 * math.cos(aim + r * k / 10), oy - 1500 * math.sin(aim + r * k / 10)) for k in range(-10, 11)]
        layer = Image.new('RGBA', (SIZE, SIZE), (0, 0, 0, 0))
        ImageDraw.Draw(layer).polygon(pts, fill=fill)
        beam.alpha_composite(layer)
    night.alpha_composite(beam.filter(ImageFilter.GaussianBlur(5)))
    # the flashlight's head
    nd = ImageDraw.Draw(night)
    c, n = (math.cos(aim), -math.sin(aim)), (math.sin(aim), math.cos(aim))
    at = lambda f, s: (ox + c[0] * f + n[0] * s, oy + c[1] * f + n[1] * s)
    nd.polygon([at(-190, -46), at(-40, -46), at(46, -104), at(46, 104), at(-40, 46), at(-190, 46)], fill=(46, 50, 70, 255))
    nd.polygon([at(40, -100), at(72, -100), at(72, 100), at(40, 100)], fill=(255, 246, 200, 255))

    # the ghost: a round head, a hem of three waves
    g = Image.new('L', (SIZE, SIZE), 0)
    gd = ImageDraw.Draw(g)
    cx, top, w, bottom = 590, 190, 236, 740
    gd.ellipse([cx - w, top, cx + w, top + 2 * w], fill=255)
    gd.rectangle([cx - w, top + w, cx + w, bottom - 50], fill=255)
    for k in range(3):
        x0 = cx - w + k * (2 * w / 3)
        gd.ellipse([x0, bottom - 130, x0 + 2 * w / 3, bottom + 30], fill=255)
    shadow = Image.new('RGBA', (SIZE, SIZE), (20, 12, 40, 0))
    shadow.putalpha(g.filter(ImageFilter.GaussianBlur(26)).point(lambda v: v * 150 // 255))
    night.alpha_composite(ImageChops.offset(shadow, 18, 26))
    body = gradient(SIZE, (255, 255, 255), (196, 214, 246))
    night.paste(body, (0, 0), g)
    nd = ImageDraw.Draw(night)
    for x in (-84, 84):
        nd.ellipse([cx + x - 42, 372, cx + x + 42, 492], fill=(34, 24, 70, 255))
        nd.ellipse([cx + x - 22, 392, cx + x + 4, 422], fill=(255, 255, 255, 255))
    nd.ellipse([cx - 54, 530, cx + 54, 640], fill=(34, 24, 70, 255))

    img.paste(night, (0, 0), badge)
    return img

def main():
    image = draw()
    if '--preview' in sys.argv:
        path = sys.argv[sys.argv.index('--preview') + 1]
        sheet = Image.new('RGBA', (16 + 32 + 64 + 256 + 50, 256), (52, 32, 20, 255))
        x = 10
        for s in (16, 32, 64, 256):
            sheet.alpha_composite(image.resize((s, s), Image.LANCZOS), (x, (256 - s) // 2))
            x += s + 10
        sheet.save(path)
        return
    out = os.path.join('native', 'runtime', 'win', 'polterscreen.ico')
    sizes = [(16, 16), (24, 24), (32, 32), (48, 48), (64, 64), (128, 128), (256, 256)]
    image.resize((256, 256), Image.LANCZOS).save(out, sizes=sizes)
    png = os.path.join('tools', 'package', 'polterscreen.png')
    image.resize((512, 512), Image.LANCZOS).save(png)
    android = os.path.join('native', 'android', 'app', 'src', 'main', 'res', 'mipmap-xxxhdpi', 'ic_launcher.png')
    image.resize((512, 512), Image.LANCZOS).save(android)
    print('wrote', out, png, 'and', android)


if __name__ == '__main__':
    main()
