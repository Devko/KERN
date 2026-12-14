#!/usr/bin/env python3
"""The README's banner (docs/media/banner.png): the KERN wordmark over a step-sequencer strip.

Drawn with the UI's own fonts (Barlow Condensed) and the default theme's track colours. No Akai
artwork. Needs Pillow.

    python3 kern/ui/tools/readme-banner.py [OUT_PNG]
"""
import os
import random
import sys

from PIL import Image, ImageDraw, ImageFont

HERE = os.path.dirname(os.path.abspath(__file__))
FONTS = os.path.join(HERE, '..', 'assets', 'fonts')
OUT = sys.argv[1] if len(sys.argv) > 1 else os.path.join(HERE, '..', '..', '..', 'docs', 'media', 'banner.png')

W, H = 1600, 520
BG, CREAM, GREY, AMBER = (18, 17, 15), (237, 230, 214), (132, 126, 114), (232, 160, 60)
TRACKS = [(207, 150, 110), (110, 194, 207), (207, 200, 110), (166, 122, 211), (207, 110, 171)]


def font(name, size):
    return ImageFont.truetype(os.path.join(FONTS, name), size)


def main():
    img = Image.new('RGB', (W, H), BG)
    d = ImageDraw.Draw(img)

    # Step strip along the bottom: five tracks of 32 steps, a Euclid-ish pattern each, one playhead.
    rnd = random.Random(7)
    x0, x1, y0 = 80, W - 80, 330
    step_w = (x1 - x0) / 32
    patterns = [
        [i % 8 == 0 for i in range(32)],
        [i % 16 == 4 or i % 16 == 12 for i in range(32)],
        [i % 2 == 0 or (i % 4 == 3 and rnd.random() < .5) for i in range(32)],
        [i % 4 == 2 for i in range(32)],
        [rnd.random() < .22 for i in range(32)],
    ]
    play = 19
    for t, (col, pat) in enumerate(zip(TRACKS, patterns)):
        y = y0 + t * 36
        for i in range(32):
            x = x0 + i * step_w
            on = pat[i]
            c = col if on else (36, 34, 31)
            if i == play:
                c = CREAM if on else (70, 66, 60)
            d.rectangle([x + 2, y, x + step_w - 3, y + 24], fill=c)
    x = x0 + play * step_w + step_w / 2
    d.line([x, y0 - 14, x, y0 + 5 * 36 - 8], fill=CREAM, width=2)

    # Wordmark and tagline.
    d.text((x0 - 4, 28), 'KERN', font=font('BarlowCondensedTF-Bold.ttf', 230), fill=CREAM)
    d.text((x0 + 4, 276), 'A STANDALONE GROOVEBOX FOR THE AKAI FORCE', font=font('BarlowCondensedTF-Medium.ttf', 34),
           fill=GREY)
    # Beta chip, top right.
    bf = font('BarlowCondensedTF-Bold.ttf', 40)
    d.rounded_rectangle([W - 80 - 150, 60, W - 80, 118], radius=6, outline=AMBER, width=3)
    d.text((W - 80 - 75, 89), 'BETA', font=bf, fill=AMBER, anchor='mm')
    d.text((W - 80, 140), 'boots from an SD card', font=font('BarlowCondensedTF-Medium.ttf', 26), fill=GREY, anchor='ra')
    d.text((W - 80, 174), 'stock Force untouched', font=font('BarlowCondensedTF-Medium.ttf', 26), fill=GREY, anchor='ra')

    img.save(OUT)


if __name__ == '__main__':
    main()
