"""python tools/hud_font.py <Roboto[wdth,wght].ttf> live/hudfont.bin

Draws the printable ASCII letters of a font, regular and bold, into the picture that the frame rate window takes its text
from (live/Live.java). The interpolation runs outside any app, where loading a font can crash (a Nothing A024 with
Android 17), so the letters are drawn here, once, and the phone only copies pixels. Roboto from Google Fonts (OFL-1.1),
the variable font: https://github.com/google/fonts/tree/main/ofl/roboto. Needs Pillow.

The file, gzipped, big-endian: "FGHF", version 1, the size the letters were drawn at (em, pixels), the number of weights;
then for each weight, for each letter from space to tilde: advance (1/64 px), left, top (from the baseline, down is +),
width, height, then width x height bytes of coverage.
"""
import gzip, struct, sys
from PIL import Image, ImageDraw, ImageFont

EM = 112
WEIGHTS = (400, 700)  # regular, bold


def main(font_path, out_path):
    out = bytearray(b'FGHF' + struct.pack('>BHB', 1, EM, len(WEIGHTS)))
    for weight in WEIGHTS:
        f = ImageFont.truetype(font_path, EM)
        axes = [a['name'] for a in f.get_variation_axes()]
        f.set_variation_by_axes([weight if n == b'Weight' else 100 for n in axes])
        for code in range(32, 127):
            ch = chr(code)
            advance = round(f.getlength(ch) * 64)
            x0, y0, x1, y1 = f.getbbox(ch, anchor='ls') if ch != ' ' else (0, 0, 0, 0)
            w, h = x1 - x0, y1 - y0
            pixels = b''
            if w > 0 and h > 0:
                im = Image.new('L', (w, h), 0)
                ImageDraw.Draw(im).text((-x0, -y0), ch, font=f, fill=255, anchor='ls')
                pixels = im.tobytes()
            out += struct.pack('>ihhHH', advance, x0, y0, w, h) + pixels
    # mtime 0: the same font gives the same file
    with open(out_path, 'wb') as o:
        o.write(gzip.compress(bytes(out), compresslevel=9, mtime=0))
    print(out_path, len(out), 'bytes,', 'gzipped', len(gzip.compress(bytes(out), 9, mtime=0)))


if __name__ == '__main__':
    main(*sys.argv[1:3])
