#!/usr/bin/env python3
"""Build a 1120x550 flow-field texture from the user's red arrow annotation.
R,G = signed tangent direction (0.5 = zero), B = strength mask near strokes."""
from pathlib import Path
import numpy as np
from PIL import Image, ImageFilter, ImageDraw

ROOT = Path(__file__).resolve().parents[1]
A = ROOT / 'assets'
SRC = A / 'source/panel-flow-arrows.jpg'
W, H = 1120, 550

def blur(arr, radius):
    # arr float 0..1 (2D or 3D)
    if arr.ndim == 2:
        im = Image.fromarray(np.clip(arr * 255, 0, 255).astype('uint8'), 'L')
        return np.asarray(im.filter(ImageFilter.GaussianBlur(radius))).astype(np.float32) / 255.0
    chans = [blur(arr[..., i], radius) for i in range(arr.shape[2])]
    return np.stack(chans, axis=-1)

def main():
    im = Image.open(SRC).convert('RGB')
    a = np.asarray(im).astype(np.int32)
    r, g, b = a[..., 0], a[..., 1], a[..., 2]
    red = ((r > 150) & (r > g + 55) & (r > b + 45) & (g < 140) & (b < 140)).astype(np.float32)
    m_img = Image.fromarray((red * 255).astype('uint8'), 'L').resize((W, H), Image.Resampling.LANCZOS)
    M = np.asarray(m_img).astype(np.float32) / 255.0

    S = blur(M, 2.0)
    gy, gx = np.gradient(S)
    # Structure tensor gives a stable stroke tangent even along the centreline
    # where the raw gradient vanishes.
    Jxx = blur(gx * gx, 4.0)
    Jyy = blur(gy * gy, 4.0)
    Jxy = blur(gx * gy, 4.0)
    theta = 0.5 * np.arctan2(2.0 * Jxy, Jxx - Jyy)   # normal orientation
    tx, ty = -np.sin(theta), np.cos(theta)            # tangent along stroke

    Y, X = np.mgrid[0:H, 0:W].astype(np.float32)
    sign = np.ones((H, W), np.float32)
    # top and bottom streams: left -> right
    sign = np.where(Y < H * 0.22, np.where(tx >= 0, 1.0, -1.0), sign)
    sign = np.where(Y > H * 0.70, np.where(tx >= 0, 1.0, -1.0), sign)
    # right feather arrows: mostly rightward; steep ones follow their vertical direction
    right = X > W * 0.72
    rsign = np.where(np.abs(tx) >= 0.35, np.where(tx >= 0, 1.0, -1.0),
                     np.where(Y > H * 0.48, np.where(ty >= 0, 1.0, -1.0), np.where(ty >= 0, 1.0, -1.0)))
    sign = np.where(right, rsign, sign)
    # central swirl: clockwise around its centre
    cx, cy = 405.0, 190.0
    refx, refy = -(Y - cy), (X - cx)
    swsign = np.where(tx * refx + ty * refy >= 0, 1.0, -1.0)
    center = (~right) & (Y >= H * 0.22) & (Y <= H * 0.70)
    sign = np.where(center, swsign, sign)

    rn = np.sqrt(refx * refx + refy * refy) + 1e-6
    Vx = np.where(center, refx / rn * M, tx * sign * M)
    Vy = np.where(center, refy / rn * M, ty * sign * M)
    Vx = blur(Vx, 6.0)
    Vy = blur(Vy, 6.0)
    # weighted normalization: blurring V already includes M weighting; normalise by blurred mask
    norm = np.sqrt(Vx * Vx + Vy * Vy) + 1e-6
    Vx /= norm
    Vy /= norm
    strength = np.clip(blur(M, 7.0) * 2.0, 0.0, 1.0)
    # suppress directions far from strokes
    Vx *= (strength > 0.04)
    Vy *= (strength > 0.04)

    out = np.zeros((H, W, 4), dtype=np.uint8)
    out[..., 0] = np.clip((Vx * 0.5 + 0.5) * 255, 0, 255).astype('uint8')
    out[..., 1] = np.clip((Vy * 0.5 + 0.5) * 255, 0, 255).astype('uint8')
    out[..., 2] = np.clip(strength * 255, 0, 255).astype('uint8')
    out[..., 3] = 255
    (A / 'flowfield.rgba').write_bytes(out.tobytes())

    # direction preview (small line segments over the annotated image)
    prev = im.resize((W, H), Image.Resampling.LANCZOS).convert('RGB')
    d = ImageDraw.Draw(prev)
    for y in range(6, H, 12):
        for x in range(6, W, 12):
            if strength[y, x] > 0.35:
                vx, vy = Vx[y, x], Vy[y, x]
                d.line((x, y, x + vx * 7, y + vy * 7), fill=(120, 255, 90), width=1)
    prev.save(A / 'source/flowfield_preview.png')
    print('flowfield.rgba', W, H, 'bytes', out.size, 'coverage', round(float((strength > 0.05).mean()), 3))

if __name__ == '__main__':
    main()
