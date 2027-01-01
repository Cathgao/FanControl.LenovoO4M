"""Small original stroke outlines for empty slots in the V8 Setup font."""
from struct import pack, pack_into, unpack_from

from o4mf_font import checksum
from o4mf_rom import require, sha

# 24-unit design square. Horizontal and vertical stems are two units thick.
def h(x, y, end):
    return [(x,y), (end,y), (end,y+2), (x,y+2)]


def v(x, y, end):
    return [(x,y), (x+2,y), (x+2,end), (x,end)]


def box(x, y, right, bottom):
    return [h(x,y,right), v(x,y,bottom), h(x,bottom-2,right), v(right-2,y,bottom)]


# (cmap glyph ID, contours) for the pinned font only.
GLYPHS = {
    "十": (3130, [h(1,10,23), v(11,1,23)]),
    "压": (3204, [
        h(4,2,23), [(4,3),(6,3),(6,11),(5,18),(3,23),(1,22),(3,17),(4,11)],
        h(8,10,22), v(14,5,21), h(6,20,23), [(17,14),(19,13),(22,17),(20,18)]]),
    "令": (2013, [
        [(11,1),(13,1),(17,5),(24,9),(23,11),(16,7),(12,3),(8,7),(1,11),(0,9),(7,5)],
        [(10,7),(12,6),(15,10),(13,11)],
        [(4,12),(20,12),(20,14),(13,20),(11,19),(17,14),(4,14)],
        [(6,17),(7,15),(17,21),(16,23)]]),
    "充": (2622, [
        [(10,1),(12,0),(14,4),(12,5)], h(1,4,23),
        [(10,5),(12,6),(7,11),(18,10),(18,12),(4,13),(3,11)],
        [(15,8),(17,7),(22,13),(20,14)],
        [(8,12),(10,12),(9,18),(6,21),(2,23),(1,21),(5,19),(7,17)],
        [(14,12),(16,12),(16,20),(20,20),(21,16),(23,17),(22,22),(15,22),(14,21)]]),
    "流": (9786, [
        [(2,3),(3,1),(7,4),(6,6)], [(1,10),(2,8),(6,11),(5,13)],
        [(5,14),(7,15),(3,23),(1,22)], [(13,1),(15,0),(17,4),(15,5)], h(7,4,23),
        [(13,5),(15,6),(11,11),(20,10),(20,12),(8,13),(7,11)],
        [(17,8),(19,7),(23,13),(21,14)],
        [(9,14),(11,14),(10,20),(7,23),(5,22),(8,19)], v(13,14,23),
        [(17,14),(19,14),(19,21),(21,21),(21,18),(23,18),(23,22),(22,23),(18,23),(17,22)]]),
    "坏": (4168, [
        h(1,8,9), v(4,2,18), [(1,18),(9,15),(9,17),(1,20)], h(9,3,23),
        [(16,4),(18,4),(15,11),(9,17),(8,15),(13,10)], v(15,8,23),
        [(17,11),(19,10),(24,16),(22,17)]]),
    "损": (7256, [
        h(1,6,9), [(4,1),(6,1),(6,22),(5,23),(2,23),(2,21),(4,21)],
        [(1,14),(9,11),(9,13),(1,16)], *box(10,1,22,8),
        h(9,10,23), v(9,10,19), v(21,10,19),
        [(15,13),(17,13),(16,19),(13,22),(9,24),(8,22),(12,20),(14,18)],
        [(16,19),(17,17),(24,22),(23,24)]]),
    "丢": (1819, [
        [(3,3),(20,1),(21,3),(4,5)], h(3,8,21), v(11,4,14), h(1,13,23),
        [(10,14),(12,15),(7,21),(19,20),(19,22),(4,23),(3,21)],
        [(15,17),(17,16),(23,22),(21,23)]]),
    "短": (12518, [
        [(3,1),(5,1),(3,8),(1,8)], h(3,4,11), v(5,6,13), h(1,11,11),
        [(5,12),(7,12),(6,18),(2,23),(0,22),(4,17)], [(6,15),(8,14),(12,19),(10,20)],
        h(11,2,23), *box(12,6,22,14), [(12,16),(14,15),(16,20),(14,21)],
        [(20,15),(22,16),(19,22),(17,21)], h(10,21,24)]),
    "点": (10674, [
        v(10,1,10), h(11,4,22), *box(4,9,21,17),
        [(4,18),(6,19),(3,23),(1,22)], [(8,19),(10,18),(11,23),(9,23)],
        [(13,19),(15,18),(17,22),(15,23)], [(18,19),(20,18),(23,22),(21,23)]]),
    "游": (10033, [
        [(2,2),(3,0),(7,3),(6,5)], [(1,9),(2,7),(6,10),(5,12)],
        [(4,14),(6,15),(3,23),(1,22)], [(8,1),(10,0),(12,5),(10,6)],
        h(6,5,14), [(8,7),(10,7),(9,18),(6,23),(4,22),(7,17)],
        [(9,10),(14,10),(13,22),(12,23),(9,23),(9,21),(11,21),(12,12),(9,12)],
        [(17,0),(19,1),(15,9),(13,8)], h(16,4,23),
        [(15,9),(23,9),(23,11),(20,14),(20,22),(19,23),(16,23),(16,21),
         (18,21),(18,13),(20,11),(15,11)], h(14,15,24)]),
    "戏": (6920, [
        [(1,4),(11,4),(10,11),(7,18),(2,23),(0,22),(5,17),(8,10),(9,6),(1,6)],
        [(1,10),(2,8),(11,18),(10,20)], [(11,8),(23,6),(23,8),(11,10)],
        [(13,1),(15,1),(16,12),(18,18),(21,21),(22,17),(24,18),(23,23),
         (20,24),(16,20),(14,13)], [(17,2),(18,0),(22,3),(21,5)],
        [(20,10),(22,11),(17,18),(10,23),(9,21),(16,16)]]),
}


def outline(contours):
    points = []
    ends = []
    for stroke in contours:
        # TrueType solid contours are clockwise in font coordinates.
        require(sum(a*d-b*c for (a,b),(c,d) in zip(stroke, stroke[1:]+stroke[:1])) > 0, "winding")
        points.extend((8+10*x, 210-10*y) for x,y in stroke)
        ends.append(len(points)-1)
    xs, ys = zip(*points)
    bounds = min(xs), min(ys), max(xs), max(ys)
    header = pack(f">5h{len(ends)}HH", len(ends), *bounds, *ends, 0)
    flags = bytearray([1]*len(points))
    coords = bytearray()
    for axis, short, same in ((xs, 2, 16), (ys, 4, 32)):
        for i, (p, prev) in enumerate(zip(axis, (0,)+axis)):
            delta = p-prev
            if delta >= 0:
                flags[i] |= same
            if delta:
                flags[i] |= short
                coords.append(abs(delta))
    glyph = header + flags + coords
    return min(xs), max(ys), glyph + bytes(-len(glyph) % 4)


def extend_font(font):
    require(sha(font) == "e80b401b6f0c5c06b7869c7987c50060401d2c27ae4cff23ac90906e0d8defcb", "wrong V8 font")
    buf = bytearray(font)
    tables = {}
    for i in range(unpack_from(">H", font, 4)[0]):
        p = 12 + 16*i
        tag, _, off, size = unpack_from(">4sIII", font, p)
        tables[tag] = [p, off, size]
    head = tables[b"head"][1]
    loca = tables[b"loca"][1]
    count = tables[b"loca"][2]//2
    offsets = list(unpack_from(f">{count}H", font, loca))
    for gid, strokes in sorted(GLYPHS.values()):
        require(offsets[gid] == offsets[gid+1], "slot in use")
        xmin, ymax, glyph = outline(strokes)
        pack_into(">Hh", buf, tables[b"hmtx"][1]+4*gid, 256, xmin)
        pack_into(">Hh", buf, tables[b"vmtx"][1]+4*gid, 256, 221-ymax)
        pos = tables[b"glyf"][1] + 2*offsets[gid]
        buf[pos:pos] = glyph
        for i in range(gid+1, count):
            offsets[i] += len(glyph)//2
        for tag, layout in tables.items():
            if layout[1] >= pos:
                layout[1] += len(glyph)
            if tag == b"glyf":
                layout[2] += len(glyph)
    pack_into(f">{count}H", buf, tables[b"loca"][1], *offsets)
    maxp = tables[b"maxp"][1]
    for offset, maximum in [(6, max(sum(map(len, s)) for _, s in GLYPHS.values())),
                            (8, max(len(s) for _, s in GLYPHS.values()))]:
        pack_into(">H", buf, maxp+offset, max(maximum, unpack_from(">H", font, maxp+offset)[0]))
    pack_into(">I", buf, head+8, 0)
    for p, off, size in tables.values():
        pack_into(">III", buf, p+4, checksum(buf[off:off+size]), off, size)
    pack_into(">I", buf, head+8, (0xb1b0afba - checksum(buf)) & 0xffffffff)
    return bytes(buf)
