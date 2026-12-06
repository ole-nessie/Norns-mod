# Turns the .raw OLED dumps written by screens.cpp (128x64, one byte 0-15 a
# pixel) into 4x PNG data URIs in screens.json, with a dim pixel grid.
import base64, glob, json, os, struct, sys, zlib

def png(raw, scale=4):
    W, H = 128, 64
    w, h = W * scale, H * scale
    rows = []
    for y in range(h):
        sy = y // scale
        gap = (y % scale) == scale - 1
        row = bytearray([0])
        for x in range(w):
            lv = raw[sy * W + x // scale]
            if gap or (x % scale) == scale - 1:
                lv = lv * 0.72
            row += bytes([int(14 + lv * (244 - 14) / 15), int(15 + lv * (240 - 15) / 15), int(17 + lv * (226 - 17) / 15)])
        rows.append(bytes(row))
    def chunk(t, b):
        return struct.pack('>I', len(b)) + t + b + struct.pack('>I', zlib.crc32(t + b))
    return (b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0))
            + chunk(b'IDAT', zlib.compress(b''.join(rows), 9)) + chunk(b'IEND', b''))

raw_dir, out = sys.argv[1], sys.argv[2]
screens = {os.path.basename(f)[:-4]: 'data:image/png;base64,' + base64.b64encode(png(open(f, 'rb').read())).decode()
           for f in sorted(glob.glob(raw_dir + '/*.raw'))}
json.dump(screens, open(out, 'w'))
print(sorted(screens))
