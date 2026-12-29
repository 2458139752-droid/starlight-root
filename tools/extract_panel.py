#!/usr/bin/env python3
"""Extract the authorized reference UI art as an RGBA texture.
Bright lavender/gold pixels define the feathery silhouette; the interior glass,
controls and painted swirls are restored as opaque regions so the finished
texture matches the supplied source image.
"""
from PIL import Image, ImageFilter, ImageDraw
import numpy as np
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SRC = ROOT / 'assets/source/panel-original.jpg'
OUT = ROOT / 'assets/panel.rgba'
W, H = 1120, 550
CROP = (60, 60, 2420, 1200)      # x0, y0, x1, y1 in source pixels

def build_alpha(im):
    a = np.asarray(im).astype(np.int16)
    r, g, b = a[..., 0], a[..., 1], a[..., 2]
    bright = ((r > 135) & (g > 135) & (b > 150)) | ((r > 165) & (g > 125) & (b < 165)) | ((r > 175) & (g > 175) & (b > 175))
    m = Image.fromarray((bright * 255).astype('uint8'))
    m = m.filter(ImageFilter.MaxFilter(21)).filter(ImageFilter.MinFilter(21))
    filled = m.copy()
    ImageDraw.floodfill(filled, (0, 0), 128)
    fa = np.asarray(filled)
    alpha = np.where((fa == 255) | (fa == 0), 255, 0).astype('uint8')
    core = Image.new('L', im.size, 0)
    d = ImageDraw.Draw(core)
    # Main glass interior: painted swirl area + controls panel + top/bottom bars.
    d.ellipse((520, 150, 1400, 1120), fill=255)
    d.rounded_rectangle((960, 360, 2200, 900), radius=80, fill=255)
    d.rounded_rectangle((1780, 255, 2180, 355), radius=30, fill=255)
    d.rounded_rectangle((990, 900, 2150, 1010), radius=30, fill=255)
    alpha = np.maximum(alpha, np.asarray(core))
    # Keep only within the reference image's UI canvas (drop bright stray specks).
    alpha[:70, :] = 0
    alpha[1185:, :] = 0
    alpha[:, :50] = 0
    alpha[:, 2500:] = 0
    alpha = np.asarray(Image.fromarray(alpha).filter(ImageFilter.MinFilter(3)).filter(ImageFilter.GaussianBlur(.7)))
    return alpha

def main():
    src = Image.open(SRC).convert('RGB')
    alpha = build_alpha(src)
    rgba = np.dstack([np.asarray(src), alpha]).astype('uint8')
    im = Image.fromarray(rgba, 'RGBA').crop(CROP).resize((W, H), Image.Resampling.LANCZOS)
    OUT.write_bytes(im.tobytes())
    # preview on a mid-grey background for visual verification
    bg = Image.new('RGBA', (W, H), (105, 108, 116, 255)); bg.alpha_composite(im)
    bg.convert('RGB').save(ROOT / 'assets/source/extracted_preview.png')
    print('panel.rgba', W, H, 'bytes', W * H * 4)

if __name__ == '__main__':
    main()
