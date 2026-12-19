#!/usr/bin/env python3
"""mksynth.py DIR: images drawn at whole pixels, whose glyphs' blocks repeat (Pillow, DejaVu fonts)

shot75.jpg, shot90.jpg: a window of text lines and a side bar, 1280x800, quality 75 and 90;
term14_q75.jpg, term14_q90.jpg: a terminal's light text on dark, 14 px, 1280x800;
term16w_q85_444.jpg: dark text on white, 16 px, quality 85, 4:4:4;
chart_q80.jpg, chart_q95.jpg: a bar chart, 1024x640.
Version 85 codes their luma planes with komla-jpeg -3's contexts (kCtlVo)."""
import random
import sys
from PIL import Image, ImageDraw, ImageFont

FONTS = '/usr/share/fonts/truetype/dejavu/'


def shot():
    W, H = 1280, 800
    im = Image.new('RGB', (W, H), (255, 255, 255))
    d = ImageDraw.Draw(im)
    f = ImageFont.truetype(FONTS + 'DejaVuSans.ttf', 14)
    d.rectangle((0, 0, W, 40), fill=(40, 60, 90))
    d.rectangle((0, 40, 220, H), fill=(235, 238, 242))
    words = 'the quick brown fox jumps over lazy dog compression lossless jpeg model context mixing block'.split()
    random.seed(1)
    for y in range(60, H - 20, 20):
        x = 240
        while x < W - 100:
            wd = random.choice(words)
            d.text((x, y), wd, fill=(20, 20, 20), font=f)
            x += 9 * len(wd) + 8
    for y in range(60, H - 20, 24):
        d.text((16, y), random.choice(words).title(), fill=(50, 50, 50), font=f)
    return im


WORDS = ('int main return if else for while struct void char const static unsigned size_t printf '
         'malloc free NULL buffer index count value result error status').split()


def term(size, fg, bg, W=1280, H=800):
    im = Image.new('RGB', (W, H), bg)
    d = ImageDraw.Draw(im)
    f = ImageFont.truetype(FONTS + 'DejaVuSansMono.ttf', size)
    lh = size + 4
    for y in range(4, H - lh, lh):
        ind = random.choice([0, 0, 4, 8, 12])
        s = ' ' * ind + ' '.join(random.choice(WORDS) for _ in range(random.randint(2, 9)))
        d.text((6, y), s + ';', fill=fg, font=f)
    return im


def chart(W=1024, H=640):
    im = Image.new('RGB', (W, H), (255, 255, 255))
    d = ImageDraw.Draw(im)
    f = ImageFont.truetype(FONTS + 'DejaVuSans.ttf', 12)
    for i in range(0, 11):
        y = 40 + i * 50
        d.line((60, y, W - 20, y), fill=(220, 220, 220))
        d.text((10, y - 7), str(100 - i * 10), fill=(60, 60, 60), font=f)
    cols = [(31, 119, 180), (255, 127, 14), (44, 160, 44)]
    for k in range(24):
        x = 70 + k * 38
        for j in range(3):
            h = random.randint(30, 480)
            d.rectangle((x + j * 11, 540 - h, x + j * 11 + 9, 540), fill=cols[j])
        d.text((x, 550), 'Q%d' % (k % 4 + 1), fill=(60, 60, 60), font=f)
    return im


def main():
    out = sys.argv[1]
    for q in (75, 90):
        shot().save('%s/shot%d.jpg' % (out, q), 'JPEG', quality=q)
    for q in (75, 90):
        random.seed(7)
        term(14, (220, 220, 220), (20, 20, 20)).save('%s/term14_q%d.jpg' % (out, q), 'JPEG', quality=q)
    random.seed(8)
    term(16, (30, 30, 30), (255, 255, 255)).save(out + '/term16w_q85_444.jpg', 'JPEG', quality=85, subsampling=0)
    for q in (80, 95):
        random.seed(9)
        chart().save('%s/chart_q%d.jpg' % (out, q), 'JPEG', quality=q)


if __name__ == '__main__':
    main()
