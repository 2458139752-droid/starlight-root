#!/usr/bin/env python3
"""Extract the authorized clean base art (cream background) into transparent
panel.rgba at the 2240x1100 panel canvas size (2x HD, same 1120:550 layout)."""
from pathlib import Path
import numpy as np
from PIL import Image, ImageDraw

ROOT = Path(__file__).resolve().parents[1]
A = ROOT / 'assets'
SRC = A / 'source/panel-base.jpg'
W, H = 2240, 1100

def main():
    im = Image.open(SRC).convert('RGB')
    a = np.asarray(im).astype(np.int32)
    h, w = a.shape[:2]
    bg = np.array([255, 250, 212], dtype=np.int32)
    dist = np.sqrt(((a - bg) ** 2).sum(axis=2))
    near = (dist < 68)
    # Flood fill the exterior cream background from the image borders so
    # interior warm highlights keep their colour.
    m = Image.fromarray((near * 255).astype('uint8'), 'L')
    d = ImageDraw.Draw(m)
    px = m.load()
    # seed from every border pixel that is near-background
    stack = []
    for x in range(w):
        if near[0, x]: stack.append((x, 0))
        if near[h - 1, x]: stack.append((x, h - 1))
    for y in range(h):
        if near[y, 0]: stack.append((0, y))
        if near[y, w - 1]: stack.append((w - 1, y))
    marked = np.zeros_like(near)
    import collections
    q = collections.deque(stack)
    for p in stack: marked[p[1], p[0]] = True
    while q:
        x, y = q.popleft()
        for nx, ny in ((x + 1, y), (x - 1, y), (x, y + 1), (x, y - 1)):
            if 0 <= nx < w and 0 <= ny < h and near[ny, nx] and not marked[ny, nx]:
                marked[ny, nx] = True
                q.append((nx, ny))
    # Remove the enclosed pale-cream pocket under the lower edge: flood fill
    # from its centre using the local pocket colour (the exterior fill cannot
    # reach it and global keying would punch holes in the golden stars).
    sx0=int(w*0.507); sy0=int(h*0.805)
    seed=a[sy0,sx0]
    pocket=np.sqrt(((a-seed)**2).sum(2))<55
    if pocket[sy0,sx0] and not marked[sy0,sx0]:
        q=collections.deque([(sx0,sy0)])
        marked[sy0,sx0]=True
        while q:
            x,y=q.popleft()
            for nx,ny in ((x+1,y),(x-1,y),(x,y+1),(x,y-1)):
                if 0<=nx<w and 0<=ny<h and pocket[ny,nx] and not marked[ny,nx]:
                    marked[ny,nx]=True
                    q.append((nx,ny))
    alpha = np.where(marked, 0, 255).astype(np.float32)
    # premultiplied resize avoids cream fringes around the silhouette
    rgb = a.astype(np.float32)
    prem = Image.fromarray(np.clip(rgb * (alpha[..., None] / 255.0), 0, 255).astype('uint8'), 'RGB').resize((W, H), Image.Resampling.LANCZOS)
    am = Image.fromarray(alpha.astype('uint8'), 'L').resize((W, H), Image.Resampling.LANCZOS)
    A2 = np.asarray(am).astype(np.float32) / 255.0
    P = np.asarray(prem).astype(np.float32)
    out = np.zeros((H, W, 4), dtype=np.uint8)
    out[..., :3] = np.clip(P / np.maximum(A2[..., None], 1e-3), 0, 255).astype('uint8')
    out[..., 3] = np.asarray(am)
    (A / 'panel.rgba').write_bytes(out.tobytes())
    # preview on dark grey
    prev = Image.fromarray(out, 'RGBA')
    bgc = Image.new('RGBA', (W, H), (38, 40, 48, 255)); bgc.alpha_composite(prev)
    bgc.convert('RGB').save(A / 'source/panel-base-preview.png')
    print('panel.rgba', W, H, 'bytes', out.size)

if __name__ == '__main__':
    main()
