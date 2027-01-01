"""Restore the empty U+66F2 slot in the pinned 26AMR5 Setup font subset."""
from hashlib import sha256
from struct import pack, pack_into, unpack_from, iter_unpack
from uuid import UUID

FONT_GUID = UUID("0eeab920-cefa-4e68-8fe8-892a1d37eeb6").bytes_le
FONT_SHA = "3e0293ad921a138e1cd63969fccbb04544912c00282515241758f03e7a31c212"
CURVE_ID = 8171  # U+66F2 in both original cmap subtables


def checksum(data):
    return sum(n for n, in iter_unpack(">I", data + bytes(-len(data) % 4))) & 0xffffffff


def curve_outline():
    # Clockwise outside and six counterclockwise openings. Match the 256-em
    # grid and 19-unit stems of the neighbouring 日 and 中 glyphs.
    points = [(25, 162), (87, 162), (87, 208), (106, 208), (106, 162),
              (150, 162), (150, 208), (169, 208), (169, 162), (231, 162),
              (231, -23), (212, -23), (212, -9), (44, -9), (44, -23), (25, -23)]
    for y in (10, 86):
        for left, right in ((44, 87), (106, 150), (169, 212)):
            points += [(left, y), (right, y), (right, y+57), (left, y+57)]
    # All points on-curve, signed 16-bit deltas, no hinting instructions.
    data = pack(">5h7HH", 7, 25, -23, 231, 208, *range(15, 40, 4), 0)
    data += b"\x01" * len(points)
    for axis in zip(*points):
        data += b"".join(pack(">h", v-prev) for v, prev in zip(axis, (0,)+axis))
    return data + bytes(-len(data) % 4)


def add_curve(font):
    if sha256(font).hexdigest() != FONT_SHA:
        raise ValueError("wrong OEM font subset")
    buf = bytearray(font)
    tables = {}
    for i in range(unpack_from(">H", font, 4)[0]):
        p = 12 + 16*i
        tag, _, off, size = unpack_from(">4sIII", font, p)
        tables[tag] = (p, off, size)
    head = tables[b"head"][1]
    loca = tables[b"loca"][1]
    slot = loca + 2*CURVE_ID
    start, end = unpack_from(">HH", buf, slot)
    if start != end or unpack_from(">h", buf, head+50)[0] != 0:
        raise ValueError("expected an empty short-loca glyph")
    glyph = curve_outline()
    pack_into(">Hh", buf, tables[b"hmtx"][1]+4*CURVE_ID, 256, 25)
    for p in range(slot+2, loca+tables[b"loca"][2], 2):
        pack_into(">H", buf, p, unpack_from(">H", buf, p)[0]+len(glyph)//2)
    pos = tables[b"glyf"][1] + start*2
    buf[pos:pos] = glyph
    pack_into(">I", buf, head+8, 0)
    for tag, (p, off, size) in tables.items():
        if off >= pos:
            off += len(glyph)
        if tag == b"glyf":
            size += len(glyph)
        pack_into(">III", buf, p+4, checksum(buf[off:off+size]), off, size)
    pack_into(">I", buf, head+8, (0xb1b0afba - checksum(buf)) & 0xffffffff)
    return bytes(buf)
