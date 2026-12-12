"""Render the AL-AM-AMINE mark at any size (same geometry as src/logo.c)."""
import sys, math
import numpy as np
from PIL import Image

def render(size=1024, bg=(5, 5, 9), glow=1.0, transparent=False):
    r = size * 0.36
    cx = cy = size / 2
    ys, xs = np.mgrid[0:size, 0:size].astype(np.float32) + 0.5
    def seg(ax, ay, bx, by):
        dx, dy = bx - ax, by - ay
        h = np.clip(((xs - ax) * dx + (ys - ay) * dy) / (dx * dx + dy * dy), 0, 1)
        return np.hypot(xs - ax - dx * h, ys - ay - dy * h)
    dr = np.full(xs.shape, 1e9, np.float32)
    for i in range(6):
        a0 = -math.pi / 2 + i * math.pi / 3; a1 = a0 + math.pi / 3
        dr = np.minimum(dr, seg(cx + r * math.cos(a0), cy + r * math.sin(a0), cx + r * math.cos(a1), cy + r * math.sin(a1)))
    wr, wa = r * 0.075, r * 0.11
    cov = np.clip(wr / 2 - dr + 0.5, 0, 1)
    halo = np.exp(-dr ** 2 / (2 * (wr * 2.2) ** 2)) * 0.55
    for ax, ay, bx, by in ((cx - .46 * r, cy + .52 * r, cx, cy - .56 * r), (cx, cy - .56 * r, cx + .46 * r, cy + .52 * r)):
        d = seg(ax, ay, bx, by)
        cov = np.maximum(cov, np.clip(wa / 2 - d + 0.5, 0, 1))
        halo = np.maximum(halo, np.exp(-d ** 2 / (2 * (wa * 1.6) ** 2)) * 0.45)
    ds = 0.13 * r; dcy = cy + 0.14 * r
    dd = np.abs(xs - cx) + np.abs(ys - dcy) - ds
    cov = np.maximum(cov, np.clip(-dd + 0.7, 0, 1))
    halo = np.maximum(halo, np.exp(-np.where(dd > 0, dd, 0) ** 2 / (2 * (ds + 1) ** 2)) * 0.6)
    halo *= glow
    g = np.clip((xs - cx) / r + (ys - cy) / (r * 3), -1, 1)[..., None]
    o, p, b = np.array([255, 138, 36.]), np.array([150, 92, 255.]), np.array([56, 140, 255.])
    col = np.where(g < 0, o + (p - o) * (g + 1), p + (b - p) * g)
    out = np.empty(xs.shape + (3,)); out[:] = bg
    hal = (halo * 120 / 255)[..., None]
    out = out + (col - out) * hal
    out = out + (col - out) * cov[..., None]
    img = Image.fromarray(out.clip(0, 255).astype(np.uint8))
    if transparent:
        a = np.clip(np.maximum(cov, halo * 0.47) * 255, 0, 255).astype(np.uint8)
        img = Image.fromarray(np.dstack([col.clip(0, 255).astype(np.uint8)[..., :3], a]), "RGBA")
    return img

if __name__ == "__main__":
    d = sys.argv[1] if len(sys.argv) > 1 else "."
    render(1024).save(f"{d}/al-am-amine-logo.png")
    render(1024, transparent=True).save(f"{d}/al-am-amine-logo-transparent.png")
    render(256).save(f"{d}/al-am-amine-icon-256.png")
    print("ok")
