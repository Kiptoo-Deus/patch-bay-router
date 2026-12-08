"""Photo finish for the renders: LED bloom, gentle vignette, light sharpening
and very fine grain (kept clean: no chromatic aberration, nothing that softens). Writes <name>_final.png next to each input.

    python3 post.py renders/render_hero.png renders/render_front.png
"""
import sys
import numpy as np
from PIL import Image, ImageFilter


def finish(path, seed=3):
    im = Image.open(path).convert("RGB")
    a = np.asarray(im).astype(np.float32) / 255.0
    h, w, _ = a.shape

    # bloom: only the brightest pixels (LEDs, chrome glints) bleed
    lum = a @ np.array([0.2126, 0.7152, 0.0722], np.float32)
    mask = np.clip((lum - 0.90) / 0.10, 0, 1)[..., None]
    hot = Image.fromarray((a * mask * 255).astype(np.uint8))
    glow = np.zeros_like(a)
    for r, k in ((w / 900, 0.45), (w / 260, 0.25), (w / 90, 0.10)):
        glow += np.asarray(hot.filter(ImageFilter.GaussianBlur(r))).astype(np.float32) / 255 * k
    a = 1 - (1 - a) * (1 - glow)            # screen blend

    # lateral chromatic aberration: red slightly out, blue slightly in, toward the edges
    def scale_ch(ch, s):
        img = Image.fromarray((ch * 255).astype(np.uint8))
        nw, nh = int(round(w * s)), int(round(h * s))
        img = img.resize((nw, nh), Image.BICUBIC)
        l, t = (nw - w) // 2, (nh - h) // 2
        if s >= 1:
            img = img.crop((l, t, l + w, t + h))
        else:
            canvas = Image.fromarray((ch * 255).astype(np.uint8)); canvas.paste(img, (-l, -t)); img = canvas
        return np.asarray(img).astype(np.float32) / 255

    # vignette
    yy, xx = np.mgrid[0:h, 0:w].astype(np.float32)
    d = np.sqrt(((xx - w / 2) / (w / 2)) ** 2 + ((yy - h / 2) / (h / 2)) ** 2) / np.sqrt(2)
    a *= (1 - 0.18 * d ** 2.2)[..., None]

    # grain: luminance-weighted, stronger in the shadows like a real sensor
    rng = np.random.default_rng(seed)
    g = rng.normal(0, 1, (h, w)).astype(np.float32)
    g = np.asarray(Image.fromarray(((g * 0.25 + 0.5).clip(0, 1) * 255).astype(np.uint8))
                   .filter(ImageFilter.GaussianBlur(0.6))).astype(np.float32) / 255 - 0.5
    a += (g * (0.006 * (1.2 - lum)))[..., None]

    out = path.replace(".png", "_final.png")
    img = Image.fromarray((a.clip(0, 1) * 255 + 0.5).astype(np.uint8))
    img = img.filter(ImageFilter.UnsharpMask(radius=1.2, percent=45, threshold=2))
    img.save(out)
    print("wrote", out)


for p in sys.argv[1:]:
    finish(p)
