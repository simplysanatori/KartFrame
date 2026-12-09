#!/usr/bin/env python3
"""Draws KartFrame's library art: the logo, the icon and the fallback set in frame/art. Desktop only (Pillow).

  python3 -I frame/art/tools/make_art.py [--fonts DIR] [--out DIR]

Everything is drawn in code except the lettering, which is set in two SIL OFL fonts from the Google Fonts
repository: Saira (KARTFRAME) and Nunito ("Wii", "KF" uses Saira). They are fetched once, pinned to a commit
and checked against a SHA-256, into --fonts (default ~/.cache/kartframe/art-fonts). The fonts are never shipped.

Writes into --out (default frame/art):
  logo.png                  KARTFRAME in dark chrome over the lens ring, "Wii" in the glass (1280 wide,
                            transparent). Its tEXt chunk KartFrame-ring holds the ring's centre and outer
                            radius in pixels; kartframe-mods art-title places the logo by it.
  icon-512/256/128.png      the ring on a deep blue rounded square, chrome KF in the glass
  set/p.png, wide.png, hero.png
                            a silver-white backdrop with faint swoosh arcs, for a slot whose SteamGridDB
                            download fails; p and wide carry the logo, the hero stays text-free (Steam draws
                            the logo over it)

The proportions are the Mario Kart Wii title's on SteamGridDB wide 263653: a 416x48 title box, a ring of
radius 72 centred under the title's middle, 53 below its top, band 10. Drawn at 4x that size. The output is
the same bytes every run for the same fonts and Pillow.
"""
import argparse
import hashlib
import math
import os
import sys
import urllib.request
from pathlib import Path

from PIL import Image, ImageChops, ImageDraw, ImageFilter, ImageFont
from PIL.PngImagePlugin import PngInfo

ART = Path(__file__).resolve().parent.parent
GF = 'https://raw.githubusercontent.com/google/fonts'
FONTS = {  # file: (commit, path in the repository, sha256)
    'Saira.ttf': ('3cfea32a77637ada0e209f10d9f91e7ff9d2a32f', 'ofl/saira/Saira%5Bwdth,wght%5D.ttf',
                  '9d050fc5a01c85f74c4257c207d50b55d1e40c37308c642f974a2c5003231dde'),
    'Nunito.ttf': ('604936664fd62c14271209b51f98e7f495dd1a3e', 'ofl/nunito/Nunito%5Bwght%5D.ttf',
                   'bb55a5ca5c2042335b3991af27c4d0705d0ef41cac6164ac737fd8f2a1e85207'),
}
TITLE_FONT = ('Saira.ttf', {'wdth': 125, 'wght': 900})
WII_FONT = ('Nunito.ttf', {'wght': 800})

S = 4                                   # drawn at 4x the wide art's size
TW, TH = 416, 48                        # title box
RING_R, RING_T = 72, 10                 # outer radius and band thickness
RING_DY = 53                            # ring centre below the title's top
LOGO_W = 1280                           # shipped logo width
CHROME = [(0.00, (238, 240, 244)), (0.18, (206, 211, 219)), (0.44, (150, 157, 168)), (0.50, (72, 78, 90)),
          (0.58, (58, 63, 74)), (0.80, (104, 110, 122)), (1.00, (150, 156, 167))]
OUTLINE = (34, 38, 46, 255)


# ---- fonts ----------------------------------------------------------------------------------------------

def fonts_ready(d):
    for name, (commit, path, sha) in FONTS.items():
        f = d / name
        if not f.exists() or hashlib.sha256(f.read_bytes()).hexdigest() != sha:
            data = urllib.request.urlopen(urllib.request.Request(f'{GF}/{commit}/{path}',
                                          headers={'User-Agent': 'kartframe-art/1'}), timeout=60).read()
            if hashlib.sha256(data).hexdigest() != sha:
                sys.exit(f'make_art: {name} from {commit[:10]} does not match its SHA-256')
            d.mkdir(parents=True, exist_ok=True)
            f.write_bytes(data)
            print(f'fetched {name}')


def load(fonts, spec, size):
    name, axes = spec
    f = ImageFont.truetype(str(fonts / name), size)
    vals = []
    for a in f.get_variation_axes():
        n = a['name'].decode() if isinstance(a['name'], bytes) else a['name']
        key = 'wdth' if 'idth' in n else 'wght' if 'eight' in n else None
        vals.append(axes.get(key, a['default']))
    f.set_variation_by_axes(vals)
    return f


# ---- drawing helpers ------------------------------------------------------------------------------------

def lerp(a, b, t):
    return tuple(int(a[i] + (b[i] - a[i]) * t) for i in range(len(a)))


def vgrad(w, h, stops):
    col = Image.new('RGB', (1, h))
    px = col.load()
    for y in range(h):
        t = y / max(1, h - 1)
        for (p0, c0), (p1, c1) in zip(stops, stops[1:]):
            if p0 <= t <= p1:
                px[0, y] = lerp(c0, c1, (t - p0) / max(1e-6, p1 - p0))
                break
    return col.resize((w, h))


def text_mask(text, font, track=0.03):
    gap = int(font.size * track)
    width = int(sum(font.getlength(c) for c in text) + gap * len(text) + font.size)
    m = Image.new('L', (width, font.size * 2), 0)
    d = ImageDraw.Draw(m)
    x = 0
    for c in text:
        d.text((x, 0), c, font=font, fill=255)
        x += font.getlength(c) + gap
    return m.crop(m.getbbox())


def disc_mask(size, cx, cy, r):
    m = Image.new('L', size, 0)
    ImageDraw.Draw(m).ellipse([cx - r, cy - r, cx + r, cy + r], fill=255)
    return m


def chrome_text(font, text, w, h):
    """Text stretched to w x h (4x pixels) in dark chrome: outline, drop shadow, bevel highlights."""
    pad = 6 * S
    m = Image.new('L', (w + 2 * pad, h + 2 * pad), 0)
    m.paste(text_mask(text, font).resize((w, h), Image.LANCZOS), (pad, pad))
    W, H = m.size
    img = Image.new('RGBA', (W, H), (0, 0, 0, 0))
    sh = m.filter(ImageFilter.MaxFilter(2 * S + 1)).filter(ImageFilter.GaussianBlur(2 * S))
    img.paste((0, 0, 0, 90), (S, 2 * S), sh)
    img.paste(OUTLINE, (0, 0), m.filter(ImageFilter.MaxFilter(2 * int(1.6 * S) + 1)))
    fill = Image.new('RGB', (W, H), CHROME[0][1])
    fill.paste(vgrad(W, h, CHROME), (0, pad))
    img.paste(fill.convert('RGBA'), (0, 0), m)
    up = ImageChops.subtract(m, ImageChops.offset(m, 0, int(1.2 * S)))
    img.paste((255, 255, 255, 255), (0, 0), up.point(lambda v: v * 0.85))
    down = ImageChops.subtract(m, ImageChops.offset(m, 0, -int(1.2 * S)))
    img.paste((28, 32, 40, 255), (0, 0), down.point(lambda v: v * 0.7))
    return img, pad


def lens_ring(wii_font=None):
    """The blue ring with a lens: a white glass disc, a glossy band, highlights; "Wii" inside when given a font.
    Returns the image and its centre (the ring's outer radius is RING_R * S)."""
    R, T = RING_R * S, RING_T * S
    D = 2 * R + 8 * S
    c = D // 2
    img = Image.new('RGBA', (D, D), (0, 0, 0, 0))
    outer = disc_mask((D, D), c, c, R)
    inner = disc_mask((D, D), c, c, R - T)
    img.paste((0, 0, 0, 70), (0, 2 * S), outer.filter(ImageFilter.GaussianBlur(3 * S)))
    glass = Image.new('RGB', (D, D))
    gp = glass.load()
    for y in range(D):
        for x in range(D):
            t = min(1.0, math.hypot(x - c, y - c - 0.15 * R) / (R - T))
            gp[x, y] = lerp((255, 255, 255), (214, 226, 238), t ** 2.2)
    img.paste(glass.convert('RGBA'), (0, 0), inner)
    band = ImageChops.subtract(outer, inner)
    img.paste(vgrad(D, D, [(0, (150, 222, 252)), (0.45, (52, 176, 236)), (1, (14, 110, 196))]).convert('RGBA'),
              (0, 0), band)
    edge_o = ImageChops.subtract(outer, disc_mask((D, D), c, c, R - S))
    edge_i = ImageChops.subtract(disc_mask((D, D), c, c, R - T + S), inner)
    img.paste((10, 86, 160, 255), (0, 0), edge_o)
    img.paste((40, 140, 210, 200), (0, 0), edge_i)
    gloss = Image.new('L', (D, D), 0)
    ImageDraw.Draw(gloss).arc([c - R + T * 0.35, c - R + T * 0.35, c + R - T * 0.35, c + R - T * 0.35],
                              200, 340, fill=255, width=int(T * 0.35))
    gloss = ImageChops.multiply(gloss.filter(ImageFilter.GaussianBlur(S)), band)
    img.paste((255, 255, 255, 255), (0, 0), gloss.point(lambda v: v * 0.8))
    refl = Image.new('L', (D, D), 0)
    rr = R - T
    ImageDraw.Draw(refl).ellipse([c - rr * 0.82, c - rr * 0.92, c + rr * 0.82, c + rr * 0.05], fill=255)
    cut = Image.new('L', (D, D), 0)
    ImageDraw.Draw(cut).ellipse([c - rr * 1.1, c - rr * 0.55, c + rr * 1.1, c + rr * 0.9], fill=255)
    refl = ImageChops.subtract(refl, cut).filter(ImageFilter.GaussianBlur(3 * S))
    img.paste((255, 255, 255, 255), (0, 0), ImageChops.multiply(refl, inner).point(lambda v: v * 0.55))
    if wii_font:
        wm = text_mask('Wii', wii_font, track=0.0)
        ww = int(74 * S)
        wh = int(wm.height * ww / wm.width)
        wm = wm.resize((ww, wh), Image.LANCZOS)
        img.paste((138, 142, 150, 255), (c - ww // 2, c + 4 * S), wm)
    return img, c


# ---- the logo -------------------------------------------------------------------------------------------

def logo_4x(fonts):
    """The logo at 4x, cropped to what it draws, and its ring (cx, cy, outer r) in its pixels."""
    title, pad = chrome_text(load(fonts, TITLE_FONT, 400), 'KARTFRAME', TW * S, TH * S)
    ring, rc = lens_ring(load(fonts, WII_FONT, 200))
    W = title.width
    ty = max(0, rc - (pad + RING_DY * S))           # room above the title for the ring's top
    cy = ty + pad + RING_DY * S
    H = max(ty + title.height, cy + ring.height - rc)
    img = Image.new('RGBA', (W, H), (0, 0, 0, 0))
    img.alpha_composite(ring, (W // 2 - rc, cy - rc))
    img.alpha_composite(title, (0, ty))
    box = img.getbbox()
    return img.crop(box), (W // 2 - box[0], cy - box[1], RING_R * S)


def scaled(img, ring, width):
    k = width / img.width
    out = img.resize((width, round(img.height * k)), Image.LANCZOS)
    return out, (ring[0] * k, ring[1] * k, ring[2] * k)


def save_logo(img, ring, path):
    info = PngInfo()
    info.add_text('KartFrame-ring', '%.2f %.2f %.2f' % ring)
    img.save(path, pnginfo=info, compress_level=9)


# ---- the icon -------------------------------------------------------------------------------------------

def icon(fonts):
    """Icon B: a deep blue rounded square, the lens ring, chrome KF inside the glass (1024, drawn at 2x)."""
    N = 1024
    bg = vgrad(N, N, [(0, (40, 150, 230)), (1, (8, 60, 150))]).convert('RGBA')
    m = Image.new('L', (N, N), 0)
    ImageDraw.Draw(m).rounded_rectangle([0, 0, N - 1, N - 1], int(N * 0.2), fill=255)
    c = Image.new('RGBA', (N, N), (0, 0, 0, 0))
    c.paste(bg, (0, 0), m)
    ring, _ = lens_ring()
    k = N * 0.86 / ring.width
    ring = ring.resize((int(ring.width * k), int(ring.height * k)), Image.LANCZOS)
    c.alpha_composite(ring, ((N - ring.width) // 2, (N - ring.height) // 2))
    font = load(fonts, TITLE_FONT, 400)
    km = text_mask('KF', font)
    w = int(N * 0.52)
    h = int(km.height * w / km.width)
    kf, _ = chrome_text(font, 'KF', w, h)
    c.alpha_composite(kf, ((N - kf.width) // 2, (N - kf.height) // 2))
    return c


# ---- the fallback set -----------------------------------------------------------------------------------

def backdrop(w, h, light_at, swoosh):
    """Silver-white like the game's title screen: white around light_at (x, y in pixels), soft grey toward the
    edges, and one swoosh: a large circle (cx, cy, r in pixels) lighter inside, with a soft shadow and a pair
    of thin grey lines along its edge. Drawn at 2x and scaled down."""
    W, H = 2 * w, 2 * h
    k = 64 / max(w, h)
    small = Image.new('L', (64, 64))
    px = small.load()
    for y in range(64):
        for x in range(64):
            d = math.hypot(x - light_at[0] * k, y - light_at[1] * k) / 64
            px[x, y] = int(255 * min(1.0, d / 0.8) ** 1.5)
    t = small.resize((max(W, H), max(W, H)), Image.BICUBIC).crop((0, 0, W, H)).filter(ImageFilter.GaussianBlur(H * 0.02))
    light = Image.new('RGB', (W, H), (252, 253, 255))
    grey = vgrad(W, H, [(0, (224, 228, 235)), (1, (200, 206, 216))])
    img = Image.composite(grey, light, t)
    cx, cy, r = (2 * v for v in swoosh)
    u = min(W, H)
    shadow = Image.new('L', (W, H), 0)
    ImageDraw.Draw(shadow).ellipse([cx - r - u * 0.05, cy - r - u * 0.05, cx + r + u * 0.05, cy + r + u * 0.05], fill=255)
    ImageDraw.Draw(shadow).ellipse([cx - r, cy - r, cx + r, cy + r], fill=0)
    shadow = shadow.filter(ImageFilter.GaussianBlur(u * 0.03))
    img = Image.composite(Image.new('RGB', (W, H), (170, 176, 188)), img, shadow.point(lambda v: v * 0.22))
    inside = disc_mask((W, H), cx, cy, r).filter(ImageFilter.GaussianBlur(u * 0.01))
    img = Image.composite(vgrad(W, H, [(0, (255, 255, 255)), (1, (232, 235, 240))]), img, inside.point(lambda v: v * 0.85))
    lines = Image.new('L', (W, H), 0)
    d = ImageDraw.Draw(lines)
    lw = max(2, int(u * 0.006))
    for dr in (u * 0.012, u * 0.03):
        d.ellipse([cx - r - dr, cy - r - dr, cx + r + dr, cy + r + dr], outline=255, width=lw)
    lines = lines.filter(ImageFilter.GaussianBlur(lw * 0.4))
    img = Image.composite(Image.new('RGB', (W, H), (186, 191, 200)), img, lines.point(lambda v: v * 0.6))
    return img.resize((w, h), Image.LANCZOS).convert('RGBA')


def with_logo(bg, logo4, ring4, width, cx, cy):
    lg, _ = scaled(logo4, ring4, width)
    bg.alpha_composite(lg, (round(cx - lg.width / 2), round(cy - lg.height / 2)))
    return bg


# ---- main -----------------------------------------------------------------------------------------------

def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--fonts', type=Path, default=Path.home() / '.cache/kartframe/art-fonts')
    ap.add_argument('--out', type=Path, default=ART)
    a = ap.parse_args()
    fonts_ready(a.fonts)
    out = a.out
    (out / 'set').mkdir(parents=True, exist_ok=True)

    logo4, ring4 = logo_4x(a.fonts)
    lg, ring = scaled(logo4, ring4, LOGO_W)
    save_logo(lg, ring, out / 'logo.png')

    ic = icon(a.fonts)
    for n in (512, 256, 128):
        ic.resize((n, n), Image.LANCZOS).save(out / f'icon-{n}.png', compress_level=9)

    p = backdrop(600, 900, (300, 300), (300, 1560, 900))
    with_logo(p, logo4, ring4, 520, 300, 300).convert('RGB').save(out / 'set/p.png', compress_level=9)
    wide = backdrop(920, 430, (300, 190), (1180, 215, 520))
    with_logo(wide, logo4, ring4, 500, 310, 215).convert('RGB').save(out / 'set/wide.png', compress_level=9)
    backdrop(1920, 620, (700, 260), (2450, 310, 1000)).convert('RGB').save(out / 'set/hero.png', compress_level=9)
    print('wrote', ', '.join(str(p.relative_to(out)) for p in sorted(out.rglob('*.png'))))


if __name__ == '__main__':
    main()
