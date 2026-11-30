#!/usr/bin/env python3
"""ppm2png.py in.ppm out.png [scale] -- P6 PPM to PNG, own zlib (stored deflate) + CRC."""
import struct
import sys


def crc32(data, crc=0xFFFFFFFF, _t=[]):
    if not _t:
        for n in range(256):
            c = n
            for _ in range(8):
                c = (c >> 1) ^ 0xEDB88320 if c & 1 else c >> 1
            _t.append(c)
    for b in data:
        crc = _t[(crc ^ b) & 0xFF] ^ (crc >> 8)
    return crc


def adler32(data):
    a, b = 1, 0
    for i in range(0, len(data), 5552):
        for x in data[i:i + 5552]:
            a += x
            b += a
        a %= 65521
        b %= 65521
    return (b << 16) | a


def zlib_stored(data):
    out = bytearray(b"\x78\x01")
    pos = 0
    while True:
        blk = data[pos:pos + 65535]
        pos += len(blk)
        last = pos >= len(data)
        out += bytes([1 if last else 0]) + struct.pack("<HH", len(blk), len(blk) ^ 0xFFFF) + blk
        if last:
            break
    return bytes(out + struct.pack(">I", adler32(data)))


def chunk(kind, data):
    c = crc32(kind + data) ^ 0xFFFFFFFF
    return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", c)


def read_ppm(path):
    raw = open(path, "rb").read()
    fields, pos = [], 0
    while len(fields) < 4:
        while raw[pos:pos + 1].isspace():
            pos += 1
        if raw[pos:pos + 1] == b"#":
            pos = raw.index(b"\n", pos) + 1
            continue
        end = pos
        while not raw[end:end + 1].isspace():
            end += 1
        fields.append(raw[pos:end])
        pos = end
    assert fields[0] == b"P6"
    w, h = int(fields[1]), int(fields[2])
    return w, h, raw[pos + 1:pos + 1 + w * h * 3]


def main():
    src, dst = sys.argv[1], sys.argv[2]
    scale = int(sys.argv[3]) if len(sys.argv) > 3 else 2
    w, h, px = read_ppm(src)
    rows = bytearray()
    for y in range(h):
        line = px[y * w * 3:(y + 1) * w * 3]
        wide = bytearray()
        for x in range(w):
            wide += line[x * 3:x * 3 + 3] * scale
        for _ in range(scale):
            rows += b"\x00" + wide
    png = b"\x89PNG\r\n\x1a\n"
    png += chunk(b"IHDR", struct.pack(">IIBBBBB", w * scale, h * scale, 8, 2, 0, 0, 0))
    png += chunk(b"IDAT", zlib_stored(bytes(rows)))
    png += chunk(b"IEND", b"")
    open(dst, "wb").write(png)


if __name__ == "__main__":
    main()
