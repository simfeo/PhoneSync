"""Render the PhoneSync icon (the chasing-arrows orb) to a multi-size .ico and a PNG.

    python tools/make_icon.py

Same geometry as SyncOrb in windows/src/widgets.cpp, drawn at 1024 px and downsampled
so the small sizes stay smooth. Writes windows/resources/phonesync.ico and
windows/resources/phonesync.png.
"""
import math
import os

from PIL import Image, ImageDraw, ImageFilter

SIZE = 1024
ACCENT = (52, 211, 153)
DISC_TOP = (34, 43, 66)
DISC_BOTTOM = (21, 27, 44)
OUT_DIR = os.path.join(os.path.dirname(__file__), '..', 'windows', 'resources')


def vertical_gradient(size, top, bottom):
    img = Image.new('RGB', (size, size))
    draw = ImageDraw.Draw(img)
    for y in range(size):
        t = y / (size - 1)
        draw.line([(0, y), (size, y)], fill=tuple(int(a + (b - a) * t) for a, b in zip(top, bottom)))
    return img


def arrow_arc(draw, c, r, start_deg, span_deg, width):
    # PIL measures angles clockwise from 3 o'clock; the orb's arcs run counter-clockwise.
    steps = 48
    for i in range(steps):
        a0 = start_deg + span_deg * i / steps
        a1 = start_deg + span_deg * (i + 1) / steps + 0.6
        alpha = int(255 * (0.15 + 0.85 * (i + 1) / steps))
        draw.arc([c - r, c - r, c + r, c + r], -a1, -a0, fill=ACCENT + (alpha,), width=width)
    a = math.radians(start_deg + span_deg)
    end = (c + r * math.cos(a), c - r * math.sin(a))
    tangent = (-math.sin(a), -math.cos(a))
    normal = (math.cos(a), -math.sin(a))
    h = width * 1.6
    head = [
        (end[0] + tangent[0] * h * 1.1, end[1] + tangent[1] * h * 1.1),
        (end[0] + normal[0] * h, end[1] + normal[1] * h),
        (end[0] - normal[0] * h, end[1] - normal[1] * h),
    ]
    draw.polygon(head, fill=ACCENT + (255,))


def render():
    img = Image.new('RGBA', (SIZE, SIZE), (0, 0, 0, 0))
    c = SIZE / 2
    disc = SIZE * 0.47

    glow = Image.new('RGBA', (SIZE, SIZE), (0, 0, 0, 0))
    ImageDraw.Draw(glow).ellipse([c - disc * 1.04, c - disc * 1.04, c + disc * 1.04, c + disc * 1.04],
                                 fill=ACCENT + (90,))
    img = Image.alpha_composite(img, glow.filter(ImageFilter.GaussianBlur(SIZE * 0.02)))

    mask = Image.new('L', (SIZE, SIZE), 0)
    ImageDraw.Draw(mask).ellipse([c - disc, c - disc, c + disc, c + disc], fill=255)
    img.paste(vertical_gradient(SIZE, DISC_TOP, DISC_BOTTOM), (0, 0), mask)

    draw = ImageDraw.Draw(img)
    r = disc * 0.66
    width = int(SIZE * 0.07)
    arrow_arc(draw, c, r, 20, 140, width)
    arrow_arc(draw, c, r, 200, 140, width)
    return img


def main():
    big = render()
    big.resize((256, 256), Image.LANCZOS).save(os.path.join(OUT_DIR, 'phonesync.png'))
    sizes = [(s, s) for s in (16, 24, 32, 48, 64, 128, 256)]
    big.save(os.path.join(OUT_DIR, 'phonesync.ico'), sizes=sizes)
    print('wrote phonesync.ico and phonesync.png', flush=True)


if __name__ == '__main__':
    main()
