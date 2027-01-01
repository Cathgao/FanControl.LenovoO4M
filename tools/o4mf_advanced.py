"""Build or check the O4MKT2EA V8 region offline from an exact V7 DXE volume."""
import argparse
from io import BytesIO
from pathlib import Path
from struct import pack
from uuid import UUID

from PIL import ImageFont

from o4mf_hii import DRIVER, OEM_FORMSET, package, string
from o4mf_merge_dump import START, END, REGIONS, V7_FV
from o4mf_rom import (BUNDLE, LIMIT, OUTER, FONT_GUID, SETUP_GUID, check_menu,
                      files, font_data, inspect_hii, num, pack_volume, pad, put,
                      read_strings, repack_setup, require, sha, unpack)

AOD = UUID("e39ac631-48ed-445e-9042-55b34f405843").bytes_le
TOKEN = 2384
# Gray out on SystemAccess == 1, as on both the old page and its new parent link.
ACCESS = bytes.fromhex("1982120623020100")
CLOSE = b"\x29\x02"
# REF3 to the AMD warning page. Leave Accept, Decline and all capability checks intact.
LINK = pack("<BBHHHHHBHH", 15, 33, TOKEN+4, TOKEN+5, 0x4310, 0, 0xffff, 0, 11, 0) + AOD
PERCENT = ("-0.362%", "-0.375%", "-0.400%", "-0.425%", "-0.450%", "-0.475%")
LABELS = {
    "en-US": ("SB Clock Spread Spectrum", "CG1_PLL Spread Spectrum",
              "SB Spread Spectrum (%)", "CG1_PLL modulation", "AMD Overclocking", "Precision Boost Overdrive / PPT"),
    "fr-FR": ("SB Spread Spectrum", "CG1_PLL Spread Spectrum",
              "Modulation SB (%)", "Modulation CG1_PLL", "AMD Overclocking", "Precision Boost Overdrive / PPT"),
    "zh-chs": ("SB 时钟调制 (SSC)", "CG1_PLL Spread Spectrum",
               "SB 调制 (%)", "CG1_PLL 调制", "AMD 超频", "处理器功耗限制 (PBO / PPT)"),
}


def labels(lang):
    return LABELS[lang] + PERCENT if lang != "x-UEFI-AMI" else ("",)*12


def move_controls(pkg):
    # Offsets relative to the V7 forms package including its four-byte header.
    require(pkg[0x2caf:0x2cb7] == ACCESS and pkg[0x6a54:0x6a5a] == bytes.fromhex("01867728d607")
            and pkg[0x6ab1:0x6ab3] == CLOSE, "unexpected V7 forms")
    block = bytearray(pkg[0x2ce1:0x2d50])
    # Only change string references. Keep both original questions and the
    # SuppressIf that hides the percentage when the switch is Disabled.
    for i, off in enumerate((2, 4, 0x32, 0x34)):
        require(num(block, off, 2) == 0x168+i, "wrong clock control")
        put(block, off, TOKEN+i, 2)
    for i in range(6):
        off = 0x41 + 7*i
        require(block[off] == 9 and num(block, off+2, 2) == 0x16c+i, "unexpected percentage")
        put(block, off+2, TOKEN+6+i, 2)
    return package(2, pkg[4:0x2ce1] + pkg[0x2d50:0x6ab1] + ACCESS + block + LINK + CLOSE + pkg[0x6ab1:])


def patch(item):
    pe = bytearray(item[0x7c:0x78+num(item, 0x78, 3)])
    opt = num(pe, 60) + 24
    pos = num(pe, opt+128) + 0x60 + 20
    edits = []
    for lang in (None, *LABELS, "x-UEFI-AMI"):
        end = pos + num(pe, pos, 3)
        pkg = pe[pos:end]
        if lang is None:
            new = move_controls(pkg)
        else:
            key, strings = read_strings(pkg)
            require(key == lang and len(strings) == TOKEN, "wrong V7 string table")
            new = package(4, pkg[4:-1] + b"".join(map(string, labels(lang))) + b"\0")
        edits.append((pos, end, new))
        pos = end
    require(pe[pos:pos+4] == b"\x04\0\0\xdf", "missing HII end")
    return repack_setup(item, pe, edits)


def prepare(source):
    require(len(source) == 0x1000000 and sha(source[OUTER:END]) == V7_FV
            and sha(source[START:END]) == REGIONS["v7"][1], "expected this board's 16 MiB V7 image")
    inner = unpack(source)
    original = list(files(inner[16:]))
    setup, = (f for f in original if f[:16] == SETUP_GUID)
    old, new = pad(setup), pad(patch(setup))
    growth = len(new) - len(old)
    free = len(inner) - 16 - 72 - sum(len(pad(f)) for f in original)
    require(0 < growth <= free and inner.count(old) == 1, "insufficient V7 FV space")
    # Consume only existing erased space at the end. No FV size/header changes.
    return inner.replace(old, new)[:-growth]


def check_aod(items):
    # Both CPU variants embed the same standalone forms package in .data.
    packages = [f[0xf368:0xf368+0x385e] for f in items if f[0xf36e:0xf37e] == AOD]
    require(len(packages) == 2 and packages[0] == packages[1], "unexpected AMD form sets")
    guid, refs, _ = inspect_hii(bytes(20) + packages[0] + package(0xdf, b""))
    require(guid == LINK[17:] and [(page, num(op, 13, 2)) for page, op in refs
            if op[0] == 15 and (page == 11 or page == 12 and num(op, 13, 2) == 16)]
            == [(11, 12), (11, 13), (12, 16)], "broken AMD warning or PBO route")
    require([(num(op, 8, 2), num(op, 10, 2)) for page, op in refs
             if page == 16 and 0x65 <= num(op, 6, 2) <= 0x69]
            == [(0xf000, off) for off in (0x8e, 0x8f, 0x90, 0x94, 0x9c)], "PBO controls missing")


def verify(source, region, expected):
    require(len(region) == END-START, "wrong region size")
    rom = source[:START] + region + source[END:]
    require(rom[:BUNDLE] == source[:BUNDLE] and rom[LIMIT:] == source[LIMIT:], "outside DXE container")
    list(files(rom[OUTER:END]))
    inner = unpack(rom)
    require(inner == expected, "unexpected decompressed data")
    items = list(files(inner[16:]))
    before = list(files(unpack(source)[16:]))
    require(len(items) == len(before) == 639 and
            [f[:16] for f, old in zip(items, before) if f != old] == [SETUP_GUID], "non-Setup change")
    check_aod(items)
    setup, driver, font = (next(f for f in items if f[:16] == g) for g in (SETUP_GUID, DRIVER, FONT_GUID))
    check_menu(setup, driver)
    start = setup.index(SETUP_GUID, 24)
    guid, refs, langs = inspect_hii(setup[start:start+num(setup, start+16)])
    advanced = [(page, op) for page, op in refs if num(op, 6, 2) in (0xab, 0xac, 0x4310)]
    require(guid == OEM_FORMSET and [page for page, _ in advanced] == [0x2877]*3, "duplicate or misplaced question")
    switch, percent, link = [op for _, op in advanced]
    require(switch[6:] == bytes.fromhex("ab0001000501101000ff00") and
            percent[6:] == bytes.fromhex("ac00010011011010000500") and link == LINK,
            "wrong Setup fields or AMD link")
    require(setup.count(ACCESS + switch) == 1 and setup.count(LINK + CLOSE + CLOSE) == 1
            and setup.count(bytes.fromhex("0a821206ab000000") + percent) == 1, "missing condition")
    for lang, strings in langs.items():
        require(strings[TOKEN:] == list(labels(lang)), "bad menu strings")
    face = ImageFont.truetype(BytesIO(font_data(font)), 24)
    for ch in set("".join(labels("zh-chs"))) - {" "}:
        require(face.getmask(ch).getbbox(), f"missing glyph {ch}")
    print("PASS V8 Setup, SSC, AMD warning -> PBO, font and 638 unchanged files")
    return rom


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("v7", type=Path)
    parser.add_argument("region", type=Path)
    parser.add_argument("--verify", action="store_true")
    args = parser.parse_args()
    source = args.v7.read_bytes()
    expected = prepare(source)
    data = args.region.read_bytes() if args.verify else pack_volume(source, expected)[START:END]
    verify(source, data, expected)
    if args.verify:
        require(sha(data) == REGIONS["v8"][1], "region differs from the pinned V8 test build")
    if not args.verify:
        with args.region.open("xb") as out:
            out.write(data)
        require(args.region.read_bytes() == data, "region readback failed")
    print("Region SHA256", sha(data))
