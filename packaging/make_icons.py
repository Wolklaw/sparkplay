"""Draw the Spark Play icon: a handheld (body, screen, d-pad, button) on a dark tile, with the
magenta and cyan channels slipping out of register behind the mint mark. Same 32-unit grid as
Mark in frontend/sparkplay/library.py.

Writes packaging/icons/spark-play.svg, spark-play-<size>.png and spark-play.ico (Windows).  Needs Pillow (the app doesn't).
"""

import os

from PIL import Image, ImageDraw

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "icons")
SIZES = (16, 22, 24, 32, 48, 64, 128, 256)
SS = 8
TILE, EDGE = "#0b1a1c", "#1f6a66"
MINT, CH_A, CH_B = "#3de8c8", "#ff2e88", "#22d8ff"
STROKE = 1.2
SLIP = 0.7
RECTS = ((9, 4.5, 23, 27.5), (12, 8, 20, 15))
DOTS = ((18.6, 22.2), (20.6, 20.2))   # A and B, centres
DOT = 1.7
LINES = ((12, 21.5, 16, 21.5), (14, 19.5, 14, 23.5))


def svg() -> str:
    def layer(dx, c):
        out = [f'  <rect x="{x0 + dx:g}" y="{y0:g}" width="{x1 - x0:g}" height="{y1 - y0:g}" '
               f'fill="none" stroke="{c}" stroke-width="{STROKE:g}"/>' for x0, y0, x1, y1 in RECTS]
        out += [f'  <line x1="{a + dx:g}" y1="{b:g}" x2="{cc + dx:g}" y2="{d:g}" stroke="{c}" '
                f'stroke-width="{STROKE:g}"/>' for a, b, cc, d in LINES]
        out += [f'  <rect x="{x - DOT / 2 + dx:g}" y="{y - DOT / 2:g}" width="{DOT:g}" '
                f'height="{DOT:g}" fill="{c}"/>' for x, y in DOTS]
        return "\n".join(out)
    return "\n".join([
        '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 32 32" width="32" height="32">',
        f'  <rect x="0.5" y="0.5" width="31" height="31" rx="1" fill="{TILE}" stroke="{EDGE}"/>',
        layer(-SLIP, CH_A), layer(SLIP, CH_B), layer(0, MINT), "</svg>", ""])


def png(size: int) -> Image.Image:
    s = size * SS
    k = s / 32
    im = Image.new("RGBA", (s, s), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    edge = max(k, SS)
    d.rounded_rectangle((0, 0, s - 1, s - 1), radius=k, fill=EDGE)
    d.rounded_rectangle((edge, edge, s - 1 - edge, s - 1 - edge), radius=max(0, k - edge), fill=TILE)
    layers = ((-SLIP, CH_A), (SLIP, CH_B), (0, MINT)) if size >= 24 else ((0, MINT),)
    for dx, c in layers:
        w = max(STROKE * k, 1.2 * SS)
        h = w / 2
        for x0, y0, x1, y1 in RECTS:
            L, R, Tp, B = (x0 + dx) * k, (x1 + dx) * k, y0 * k, y1 * k
            for box in ((L - h, Tp - h, R + h, Tp + h), (L - h, B - h, R + h, B + h),
                        (L - h, Tp - h, L + h, B + h), (R - h, Tp - h, R + h, B + h)):
                d.rectangle(box, fill=c)
        for a, b, cc, dd in LINES:
            if b == dd:
                d.rectangle(((a + dx) * k, b * k - h, (cc + dx) * k, b * k + h), fill=c)
            else:
                d.rectangle(((a + dx) * k - h, b * k, (a + dx) * k + h, dd * k), fill=c)
        for x, y in DOTS:
            d.rectangle(((x - DOT / 2 + dx) * k, (y - DOT / 2) * k,
                         (x + DOT / 2 + dx) * k, (y + DOT / 2) * k), fill=c)
    return im.resize((size, size), Image.Resampling.LANCZOS)


def main():
    os.makedirs(OUT, exist_ok=True)
    with open(os.path.join(OUT, "spark-play.svg"), "w", encoding="utf-8", newline="\n") as f:
        f.write(svg())
    for size in SIZES:
        png(size).save(os.path.join(OUT, f"spark-play-{size}.png"))
    big = png(256)
    big.save(os.path.join(OUT, "spark-play.ico"), sizes=[(s, s) for s in (16, 24, 32, 48, 64, 128, 256)],
             append_images=[png(s) for s in (16, 24, 32, 48, 64, 128)])
    print(f"wrote icons/spark-play.svg, spark-play.ico and {len(SIZES)} PNGs")


if __name__ == "__main__":
    main()
