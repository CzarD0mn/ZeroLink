#!/usr/bin/env python3
"""Draw ZeroLink's launcher icons (needs python3-pil): an envelope with
radio waves. Writes share/applaunch/zerolink{,_100,_80}.png and icon-256.png."""
import os
from PIL import Image, ImageDraw

def icon(size):
    s = 4 * size  # draw large, then downsample for smooth edges
    img = Image.new("RGBA", (s, s), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    d.rounded_rectangle([0, 0, s - 1, s - 1], radius=s // 6, fill=(18, 38, 92, 255))
    # envelope
    x0, y0, x1, y1 = s * 0.14, s * 0.40, s * 0.66, s * 0.80
    w = max(2, s // 28)
    d.rectangle([x0, y0, x1, y1], outline=(255, 255, 255, 255), width=w, fill=(30, 60, 140, 255))
    d.line([x0, y0, (x0 + x1) / 2, (y0 + y1) / 2 + s * 0.02, x1, y0], fill=(255, 255, 255, 255), width=w, joint="curve")
    # waves from the top right
    cx, cy = s * 0.70, s * 0.36
    for i, r in enumerate((0.10, 0.19, 0.28)):
        rr = s * r
        d.arc([cx - rr, cy - rr, cx + rr, cy + rr], start=-90, end=0, fill=(255, 210, 0, 255), width=w)
    d.ellipse([cx - s * 0.03, cy - s * 0.03, cx + s * 0.03, cy + s * 0.03], fill=(255, 210, 0, 255))
    return img.resize((size, size), Image.LANCZOS)

out = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "share", "applaunch")
os.makedirs(out, exist_ok=True)
icon(100).save(os.path.join(out, "zerolink.png"))
icon(100).save(os.path.join(out, "zerolink_100.png"))
icon(80).save(os.path.join(out, "zerolink_80.png"))
icon(256).save(os.path.join(out, "icon-256.png"))
print("icons written to", os.path.normpath(out))
