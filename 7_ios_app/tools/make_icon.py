"""Draws the app icon (1024 px, no alpha as App Store Connect wants).   python tools/make_icon.py"""
from PIL import Image, ImageDraw, ImageFont

S = 1024
img = Image.new("RGB", (S, S))
d = ImageDraw.Draw(img)
for y in range(S):
    t = y / S
    d.line([(0, y), (S, y)], fill=(int(12 + 6 * t), int(28 + 60 * t), int(56 + 50 * t)))
c, r, w = S // 2, 340, 60
box = [c - r, c - r, c + r, c + r]
d.arc(box, 0, 360, fill=(40, 70, 90), width=w)
d.arc(box, -90, -90 + 0.73 * 360, fill=(52, 211, 153), width=w)
font = "C:/Windows/Fonts/segoeuib.ttf"
d.text((c, c - 20), "OBD", font=ImageFont.truetype(font, 185), fill="white", anchor="mm")
d.text((c, c + 130), "73 %", font=ImageFont.truetype(font, 90), fill=(52, 211, 153), anchor="mm")
img.save("OBD2Logger/Assets.xcassets/AppIcon.appiconset/AppIcon.png")
