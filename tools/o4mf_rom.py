"""Offline O4MKT2EA-only builder. Never opens a device or edits the input."""
import argparse
import ctypes as ct
import ctypes.util
import hashlib
import lzma
import os
import shutil
import struct
from pathlib import Path
from uuid import UUID

from o4mf_hii import drag_packages, DRAG_STRINGS
from o4mf_hii import POPUP_ACTION, INLINE_ACTION, POPUP_TOKEN, POPUP_LABELS, OEM_FORMSET
from o4mf_hii import LAUNCH_LINK, LAUNCH_STRINGS, launch_packages, VENDOR_PATH
from o4mf_hii import STOCK_COOLING, COOLING_LINK, COOLING_STRINGS, MODE_LINK, cooling_packages
from o4mf_font import FONT_GUID, add_curve, checksum
from o4mf_hii import DRIVER, SAVE, RESTORE, FIELD, SIZE, FORMSET, LINK_ID, STRINGS, form_packages, setup_link, string

ROOT = Path(__file__).resolve().parents[1]
OUTER, BUNDLE, LIMIT, END = 0xa51000, 0xb643d0, 0xee2190, 0xef0000
FV_HASH = "6136080b44b01d2f40247e82aec9ec0baba2212fa1b77cce31e41f7cdab56187"
SETUP = 0x22bb70
SETUP_GUID = UUID("899407d7-99fe-43d8-9a21-79ec328cac21").bytes_le
DB = UUID("ef9fc172-a1b2-4693-b327-6d32fc416042").bytes_le
NVRAM = UUID("6441f818-6362-4e44-b570-7dba31dd2453").bytes_le
LZMA_GUID = UUID("ee4e5898-3914-4259-9d6e-dc7bd79403cf").bytes_le
TOKEN = POPUP_TOKEN
LINK = setup_link(TOKEN)


def require(ok, msg):
    if not ok:
        raise ValueError(msg)


def sha(data):
    return hashlib.sha256(data).hexdigest()


def num(data, off, n=4):
    return int.from_bytes(data[off:off+n], "little")


def put(data, off, value, n=4):
    data[off:off+n] = value.to_bytes(n, "little")


def align(n, a=8):
    return (n + a - 1) & -a


def pad(data, a=8, fill=b"\xff"):
    return data.ljust(align(len(data), a), fill)


def header_sum(data):
    return sum(struct.unpack_from("<36H", data)) & 0xffff


def files(fv):
    require(fv[40:44] == b"_FVH" and num(fv, 32, 8) == len(fv)
            and num(fv, 48, 2) == 72 and not header_sum(fv)
            and num(fv, 56) * num(fv, 60) == len(fv), "bad FV")
    pos = 72
    while pos + 24 <= len(fv) and fv[pos:pos+24] != b"\xff"*24:
        size = num(fv, pos+20, 3)
        item = fv[pos:pos+size]
        require(size >= 24 and len(item) == size and item[23] == 0xf8 and
                not (sum(item[:23]) - item[17]) % 256, f"bad FFS at {pos:#x}")
        require((sum(item[24:]) + item[17]) % 256 == 0 if item[19] & 64
                else item[17] == 0xaa, "bad FFS data checksum")
        yield item
        pos += align(size)
    require(not fv[pos:].strip(b"\xff"), "unparsed FV tail")


def ffs(guid, kind, body):
    h = bytearray(guid + bytes([0, 0xaa, kind, 0, 0, 0, 0, 0xf8]))
    put(h, 20, len(body) + 24, 3)
    h[16] = -sum(h[:16] + h[18:23]) & 255
    return bytes(h) + body


def section(kind, body):
    return struct.pack("<I", len(body) + 4 | (kind << 24)) + body


def driver_file(pe, drag=False, popup=False, launch=False, cooling=False, inline=False):
    opt = num(pe, 60) + 24
    if inline:
        payload = INLINE_ACTION
        require(OEM_FORMSET in pe and POPUP_ACTION not in pe, "wrong inline driver")
    elif launch or cooling:
        payload = cooling_packages() if cooling else launch_packages()
        require(VENDOR_PATH in pe and POPUP_ACTION not in pe, "wrong editor owner")
    else:
        payload = POPUP_ACTION if popup else drag_packages() if drag else form_packages()
    require(pe[:2] == b"MZ" and pe[opt-24:opt-18] == b"PE\0\0\x64\x86" and
            num(pe, opt, 2) == 0x20b and num(pe, opt+68, 2) == 11 and
            num(pe, opt+156) > 0 and pe.count(payload) == 1 and
            (not popup or OEM_FORMSET in pe), "wrong DXE binary")
    routing = UUID("587e72d7-cc50-4f79-8209-ca291fc1a10f").bytes_le
    depex = b"\x02" + DB + b"\x02" + NVRAM + b"\x03\x02" + routing + b"\x03\x08"
    if drag or popup or launch or cooling or inline:
        depex = b"\x02" + DB + b"\x02" + NVRAM + b"\x03\x08"
    return ffs(DRIVER, 7, pad(section(19, depex), 4, b"\0") +
               pad(section(16, pe), 4, b"\0") + section(21, "O4MFanDxe\0".encode("utf-16le")))


def setup_entry(driver):
    if INLINE_ACTION in driver:
        return INLINE_ACTION
    if POPUP_ACTION in driver:
        return POPUP_ACTION
    if cooling_packages() in driver:
        return COOLING_LINK
    if launch_packages() in driver:
        return LAUNCH_LINK
    return LINK


def patch_setup(item, entry=LINK):
    # Pinned O4MKT2EA resource layout. Only .rsrc grows. Relocations target
    # earlier sections, so move the table itself, never change its contents.
    require(item[:16] == SETUP_GUID and item[18:20] == b"\x07\x00", "wrong Setup FFS")
    start = 0x22bbec - SETUP
    old_size = num(item, start-4, 3) - 4
    pe = bytearray(item[start:start+old_size])
    opt = num(pe, 60) + 24
    rsrc = opt + 240 + 4*40
    reloc = rsrc + 40
    require(pe[rsrc:rsrc+5] == b".rsrc" and pe[reloc:reloc+6] == b".reloc"
            and num(pe, opt+144) == 0 and num(pe, opt+32) == num(pe, opt+36) == 32,
            "unknown PE layout or signed Setup")
    base = num(pe, rsrc+20)
    pkg = base + 0x60
    end = pkg + num(pe, pkg+16)
    require(pe[pkg:pkg+16] == SETUP_GUID and pe[end-4:end] == b"\x04\0\0\xdf",
            "unknown HII resource")
    pos = pkg + 20
    inserts = []
    for lang in [None, *STRINGS, "x-UEFI-AMI"]:
        size = num(pe, pos, 3)
        if lang is None:
            where = 0x253be1 - 0x22bbec
            require(pe[pos+3] == 2 and pe[where:where+8] == bytes.fromhex("290201867728d607")
                    and pe[where-164:where-158] == bytes.fromhex("018675288f07"), "wrong cooling form")
            if entry == COOLING_LINK:
                # Extend just the stock Power -> Intelligent Cooling REF to REF3.
                # Its title, help, question ID and enclosing conditions stay intact.
                where = 0x253aef - 0x22bbec
                require(pe[where:where+len(STOCK_COOLING)] == STOCK_COOLING and
                        pe.count(STOCK_COOLING) == 1, "wrong Power menu reference")
                pe[where:where+len(STOCK_COOLING)] = COOLING_LINK[:len(STOCK_COOLING)]
                extra = COOLING_LINK[len(STOCK_COOLING):]
                where += len(STOCK_COOLING)
            else:
                extra = entry
        else:
            where = pos + size - 1
            require(pe[pos+3] == 4 and pe[pos+46:pos+num(pe, pos+4)] == lang.encode()+b"\0"
                    and pe[where] == 0, "unexpected HII language")
            if entry == COOLING_LINK:
                extra = b""
            elif entry == INLINE_ACTION:
                rows = COOLING_STRINGS.get(lang, ("", "", "", ""))
                extra = string(rows[2]) + string(rows[3])
            elif entry == LAUNCH_LINK:
                rows = LAUNCH_STRINGS.get(lang, ("", "", "", ""))
                extra = string(rows[1]) + string(rows[3])
            elif entry == POPUP_ACTION:
                extra = string(POPUP_LABELS.get(lang, ""))
            else:
                extra = string(STRINGS[lang][1] if lang in STRINGS else "")
        put(pe, pos, size + len(extra), 3)
        inserts.append((where, where, extra))
        pos += size
    require(pos == end - 4, "unexpected packages")
    return repack_setup(item, pe, inserts)


def repack_setup(item, pe, edits):
    """Replace sorted, disjoint [start, stop) ranges inside the Setup HII list."""
    start = 0x7c
    old_size = num(item, start-4, 3) - 4
    opt = num(pe, 60) + 24
    rsrc = opt + 240 + 4*40
    reloc = rsrc + 40
    base = num(pe, rsrc+20)
    pkg = base + 0x60
    end = pkg + num(pe, pkg+16)
    require(len(pe) == old_size and pe[pkg:pkg+16] == SETUP_GUID and
            pe[reloc:reloc+6] == b".reloc" and num(pe, opt+144) == 0, "wrong Setup layout")
    prev = pkg + 20
    for low, high, _ in edits:
        require(prev <= low <= high <= end-4, "overlapping or out-of-range HII edit")
        prev = high
    added = sum(len(data) - (high-low) for low, high, data in edits)
    require(added >= 0, "unexpected resource shrink")
    growth = align(added, 32)
    for offset in (pkg+16, base+0x4c, rsrc+8, opt+132):
        put(pe, offset, num(pe, offset) + added)
    for offset in (rsrc+16, reloc+12, reloc+20, opt+152, opt+8, opt+56):
        put(pe, offset, num(pe, offset) + growth)
    pe[end:end] = bytes(growth - added)
    for low, high, data in reversed(edits):
        pe[low:high] = data
    return ffs(SETUP_GUID, 7, item[24:start-4] + section(16, pe) + item[start+old_size:])


def unpack(rom):
    require(rom[BUNDLE+28:BUNDLE+44] == LZMA_GUID and num(rom, BUNDLE+44, 2) == 24,
            "wrong compression type")
    size = num(rom, BUNDLE+20, 3)
    require(num(rom, BUNDLE+24, 3) == size-24 and BUNDLE+size <= LIMIT, "invalid LZMA section")
    buf = rom[BUNDLE+48:BUNDLE+size]
    dec = lzma.decompress(buf, format=lzma.FORMAT_ALONE)
    require(len(dec) == num(buf, 5, 8) and num(dec, 12, 3) == len(dec)-12
            and dec[15] == 23, "invalid nested FV length")
    return dec


def font_data(item):
    require(item[:16] == FONT_GUID and item[28:44] == LZMA_GUID and
            num(item, 24, 3) == len(item)-24, "wrong Setup font file")
    raw = lzma.decompress(item[48:], format=lzma.FORMAT_ALONE)
    require(raw[3] == 0x19 and num(raw, 0, 3) == len(raw) == num(item, 53, 8)
            and checksum(raw[4:]) == 0xb1b0afba, "bad font section")
    return raw[4:]


def patch_font(item):
    raw = section(0x19, add_curve(font_data(item)))
    return ffs(FONT_GUID, 2, section(2, item[28:48] + compress(raw, font=True)))


def rebuild(dec, driver):
    items = list(files(dec[16:]))
    setup = next(i for i in items if i[:16] == SETUP_GUID)
    require(dec[SETUP:SETUP+len(setup)] == setup and DRIVER not in dec, "not original Setup")
    entry = setup_entry(driver)
    if entry != LINK:
        font = next(f for f in items if f[:16] == FONT_GUID)
        require(dec.count(pad(font)) == 1 and dec.index(font) > SETUP, "unexpected font placement")
        dec = dec.replace(pad(font), pad(patch_font(font)))
    inner = bytearray(dec[:SETUP] + pad(driver) + pad(patch_setup(setup, entry)) +
                      dec[SETUP+align(len(setup)):])
    length = align(len(inner)-16, 4096)
    inner.extend(b"\xff" * (16+length-len(inner)))
    put(inner, 12, length+4, 3)
    put(inner, 16+32, length, 8)
    put(inner, 16+56, length//4096)
    put(inner, 16+50, 0, 2)
    put(inner, 16+50, -header_sum(inner[16:]) & 0xffff, 2)
    return bytes(inner)


def compress(data, font=False, *, compact_font=False):
    # Firmware stores the real size and no EOS marker. Python's FORMAT_ALONE
    # encoder always emits a marker. Use liblzma >= 5.4 LZMA1EXT instead.
    class Options(ct.Structure):
        _fields_ = [("dictionary", ct.c_uint32), ("preset", ct.c_void_p),
                    ("preset_size", ct.c_uint32), ("lc", ct.c_uint32),
                    ("lp", ct.c_uint32), ("pb", ct.c_uint32), ("mode", ct.c_uint32),
                    ("nice", ct.c_uint32), ("mf", ct.c_uint32), ("depth", ct.c_uint32),
                    ("flags", ct.c_uint32), ("reserved", ct.c_uint64 * 24)]

    class Filter(ct.Structure):
        _fields_ = [("id", ct.c_uint64), ("options", ct.c_void_p)]

    path = (str(Path(shutil.which("gcc")).with_name("liblzma-5.dll"))
            if os.name == "nt" else ctypes.util.find_library("lzma"))
    lib = ct.CDLL(path)
    opt = Options()
    require(lib.lzma_lzma_preset(ct.byref(opt), ct.c_uint32(0x80000007)) == 0, "preset")
    opt.lc, opt.lp, opt.pb, opt.depth, opt.flags = 4, 0, 0, 4096, 0
    if font:
        opt.lc, opt.pb, opt.dictionary = 3, 2, 1 << 24
        if compact_font:
            opt.lc, opt.pb = 1, 1
    chain = (Filter * 2)(Filter(0x4000000000000002, ct.addressof(opt)), Filter(-1, None))
    out = ct.create_string_buffer(len(data))
    used = ct.c_size_t()
    encode = lib.lzma_raw_buffer_encode
    encode.argtypes = [ct.POINTER(Filter), ct.c_void_p, ct.c_char_p, ct.c_size_t,
                       ct.c_void_p, ct.POINTER(ct.c_size_t), ct.c_size_t]
    require(encode(chain, None, data, len(data), out, ct.byref(used), len(out)) == 0,
            "LZMA1EXT failed")
    packed = struct.pack("<BIQ", (opt.pb*5 + opt.lp)*9 + opt.lc, opt.dictionary, len(data)) + out[:used.value]
    require(lzma.decompress(packed, format=lzma.FORMAT_ALONE) == data, "LZMA round trip")
    return packed


def build(rom, driver):
    require(len(rom) == 0x1000000 and sha(rom[OUTER:END]) == FV_HASH, "need stock O4MKT2EA DXE FV")
    inner = rebuild(unpack(rom), driver)
    return pack_volume(rom, inner)


def pack_volume(rom, inner):
    packed = compress(inner)
    item = ffs(rom[BUNDLE:BUNDLE+16], 11, section(2, rom[BUNDLE+28:BUNDLE+48] + packed))
    gap = LIMIT - BUNDLE - align(len(item))
    require(gap == 0 or gap >= 24, f"insufficient space ({gap} bytes left)")
    filler = ffs(b"\xff"*16, 0xf0, b"\xff"*(gap-24)) if gap else b""
    print(f"DXE FV {len(inner)-16:#x}, compressed FFS {len(item):#x}, pad {gap} bytes")
    return rom[:BUNDLE] + pad(item) + filler + rom[LIMIT:]


def read_strings(pkg):
    # Only the string block types in this particular Aptio image.
    pos = num(pkg, 4)
    strings = [""]
    while pos < len(pkg) - 1:
        kind = pkg[pos]
        pos += 1
        if kind == 0x14:
            start = pos
            while pos + 2 <= len(pkg) and pkg[pos:pos+2] != b"\0\0":
                pos += 2
            strings.append(pkg[start:pos].decode("utf-16le"))
            pos += 2
        elif kind == 0x20:
            strings.append(strings[num(pkg, pos, 2)])
            pos += 2
        else:
            require(kind in (0x21, 0x22), "unknown string block")
            width = 1 if kind == 0x22 else 2
            strings.extend([""] * num(pkg, pos, width))
            pos += width
    require(pos == len(pkg)-1 and pkg[pos] == 0, "string package boundary")
    return pkg[46:num(pkg, 4)-1].decode("ascii"), strings


def inspect_hii(data):
    pos, frames, links, languages = 20, [], [], {}
    formset = None
    while pos < len(data):
        size = num(data, pos, 3)
        require(4 <= size <= len(data) - pos, "HII length")
        pkg = data[pos:pos+size]
        pos += size
        if pkg[3] == 4:
            lang, strings = read_strings(pkg)
            languages[lang] = strings
        elif pkg[3] == 6:
            require(pkg[4:] == bytes.fromhex("0c000000000000001601000100ffffff00"), "bad chart slot")
        elif pkg[3] == 2:
            i = 4
            while i < size:
                length = pkg[i+1] & 127
                require(2 <= length <= size - i, "IFR opcode size")
                op = pkg[i:i+length]
                i += length
                if op[0] == 14:
                    formset = op[2:18]
                if op[0] in (5, 7, 12, 15):
                    form = next(x for x in reversed(frames) if x[0] == 1)
                    links.append((num(form, 2, 2), op))
                if op[0] == 41:
                    frames.pop()
                if op[1] & 128:
                    frames.append(op)
            require(not frames, "unbalanced IFR")
        else:
            require(pkg == b"\x04\0\0\xdf" and pos == len(data), "HII end")
    return formset, links, languages


def check_menu(setup, driver):
    # Follow the resource RVA and sizes from the repacked PE, independently
    # from the insertion offsets above. Verify actual token indices and scopes.
    pe = setup[0x7c:]
    opt = num(pe, 60) + 24
    base = num(pe, opt+128)
    resource = base + num(pe, base+68)
    pkg = num(pe, resource)
    require(num(pe, resource+4) == num(pe, pkg+16)+1 and
            pkg+num(pe, pkg+16) <= base+num(pe, opt+132), "Setup resource length")
    guid, refs, langs = inspect_hii(pe[pkg:pkg+num(pe, pkg+16)])
    if cooling_packages() in driver:
        require(guid == OEM_FORMSET and STOCK_COOLING not in setup and
                [(form, op) for form, op in refs if num(op, 6, 2) == 0x18d] == [(0x2717, COOLING_LINK)],
                "missing Power -> Intelligent Cooling")
        require([num(op, 6, 2) for form, op in refs if form == 0x2875] == [0x2876, 0x190],
                "original cooling controls changed")
        start = driver.index(cooling_packages())
        page, actions, labels = inspect_hii(driver[start:start+num(driver, start+16)])
        require(COOLING_LINK[17:] == page == FORMSET and MODE_LINK[17:] == guid and
                num(MODE_LINK, 13, 2) == 0x2875 and VENDOR_PATH in driver, "wrong form targets")
        require(actions == [(1, MODE_LINK), (1, bytes.fromhex("0c8f0300040001410000ffff040000"))],
                "expected one mode reference and one direct fan action")
        for lang, rows in COOLING_STRINGS.items():
            require(labels[lang][1:] == list(rows) and langs[lang][0x78f] == rows[1] and
                    langs[lang][0x791] == rows[4] and rows[2] == POPUP_LABELS[lang],
                    "wrong cooling menu strings")
        print("Verified Power -> Intelligent Cooling -> direct fan ACTION, mode REF3 -> OEM 2875")
        return
    require(any(op[0] == 15 and num(op, 2, 2) == 0x78f and num(op, 13, 2) == 0x2875
                for _, op in refs), "missing original cooling link")
    if INLINE_ACTION in driver:
        require(guid == OEM_FORMSET and (0x2717, STOCK_COOLING) in refs and
                [op for form, op in refs if form == 0x2875] == [
                    bytes.fromhex("0591910793077628010010001410010400"),
                    bytes.fromhex("05919e079f079001010012001010010600"),
                    INLINE_ACTION[:-2]], "wrong controls or curve submenu")
        require([form for form, op in refs if num(op, 6, 2) == SAVE] == [0x2875],
                "ambiguous curve action")
        for lang, rows in COOLING_STRINGS.items():
            require(langs[lang][TOKEN:TOKEN+2] == list(rows[2:4]), "bad inline label or help")
        print("Verified stock Power link + Performance Mode ONE_OF + direct curve ACTION")
        return
    if POPUP_ACTION in driver:
        require(guid == OEM_FORMSET and LINK not in setup and
                [(form, op) for form, op in refs if num(op, 6, 2) == LINK_ID] ==
                [(0x2875, POPUP_ACTION[:-2])], "expected one direct cooling action")
        for lang, label in POPUP_LABELS.items():
            require(langs[lang][TOKEN] == label, "wrong popup title")
        print("Verified HII: Intelligent Cooling -> direct Custom Fan Curve action (no submenu)")
        return
    launch = launch_packages() in driver
    drag = drag_packages() in driver
    link = LAUNCH_LINK if launch else LINK
    payload = launch_packages() if launch else drag_packages() if drag else form_packages()
    start = driver.index(payload)
    guid, actions, labels = inspect_hii(driver[start:start+num(driver, start+16)])
    require([(form, op) for form, op in refs if num(op, 6, 2) == LINK_ID] ==
            [(0x2875, link)] and guid == link[17:] == FORMSET, "broken Setup reference")
    if drag or launch:
        require(actions == [(1, bytes.fromhex("0c8f0300040001410000ffff040000"))], "editor action")
        for lang, values in (LAUNCH_STRINGS if launch else DRAG_STRINGS).items():
            require(langs[lang][TOKEN] == labels[lang][2] == values[1] and
                    labels[lang][1:] == list(values), "wrong drag labels")
            if launch:
                require(langs[lang][TOKEN+1] == values[3] != values[1], "wrong editor help")
        if launch:
            require(POPUP_ACTION not in setup and VENDOR_PATH in driver, "unexpected direct action route")
            print("Verified HII: Intelligent Cooling -> private form and editor action")
        else:
            print("Verified HII: Intelligent Cooling -> Custom Fan Speed -> drag editor")
        return
    inputs = [op for form, op in actions if form == 1 and op[0] in (5, 7)]
    buttons = [op for form, op in actions if form == 1 and op[0] == 12]
    require(len(inputs) == SIZE and sorted(num(op, 10, 2) for op in inputs) == list(range(SIZE))
            and all(num(op, 6, 2) == FIELD+num(op, 10, 2) and num(op, 8, 2) == 1
                    and op[12] & 4 for op in inputs), "invalid native input map")
    require([num(op, 6, 2) for op in buttons] == [SAVE, RESTORE] and
            all(op[12] & 4 for op in buttons), "broken save or restore")
    for lang, values in STRINGS.items():
        require(langs[lang][TOKEN] == labels[lang][2] == values[1] and
                labels[lang][1:] == list(values), "wrong menu labels")
    print("Verified HII: Intelligent Cooling (2875) -> Custom Fan Speed, native controls, Save + Restore")


def verify(rom, result, driver):
    require(len(result) == len(rom) and result[:BUNDLE] == rom[:BUNDLE] and
            result[LIMIT:] == rom[LIMIT:], "changed data outside container")
    before, after = (list(files(r[OUTER:END])) for r in (rom, result))
    require([f for f in before if f[:16] != rom[BUNDLE:BUNDLE+16] and f[18] != 0xf0] ==
            [f for f in after if f[:16] != rom[BUNDLE:BUNDLE+16] and f[18] != 0xf0],
            "outer files changed")
    old = list(files(unpack(rom)[16:]))
    new = list(files(unpack(result)[16:]))
    require(new.count(driver) == 1, "driver mismatch")
    new.remove(driver)
    idx = next(i for i, f in enumerate(old) if f[:16] == SETUP_GUID)
    entry = setup_entry(driver)
    if entry == INLINE_ACTION:
        # Removing the new button must recover the entire OEM IFR byte for byte,
        # including mode choices, permission checks and conditions.
        def forms(item):
            pos = item.index(SETUP_GUID, 24) + 20
            return item[pos+4:pos+num(item, pos, 3)]
        require(forms(new[idx]).replace(INLINE_ACTION, b"") == forms(old[idx]),
                "stock Setup IFR modified")
    old[idx] = patch_setup(old[idx], entry)
    if entry != LINK:
        from io import BytesIO
        from PIL import ImageFont
        fi = next(i for i, f in enumerate(old) if f[:16] == FONT_GUID)
        font = font_data(new[fi])
        require(font == add_curve(font_data(old[fi])), "font readback mismatch")
        for size in (16, 24, 40):
            face = ImageFont.truetype(BytesIO(font), size)
            text = "".join(LAUNCH_STRINGS["zh-chs"][1:]) if entry == LAUNCH_LINK else POPUP_LABELS["zh-chs"]
            if entry in (COOLING_LINK, INLINE_ACTION):
                text = "".join(COOLING_STRINGS["zh-chs"][1:])
            for ch in set(text):
                if ch.isascii():
                    continue
                require(face.getlength(ch) == size and face.getmask(ch).getbbox(),
                        f"missing menu glyph U+{ord(ch):04X}")
        print("Verified all seven Chinese menu glyphs from the embedded font")
        old[fi] = new[fi]
    require(old == new and new[idx].count(entry) == 1, "inner files differ")
    check_menu(new[idx], driver)
    print(f"Verified {len(old)} original files (changed: Setup{' + font' if entry != LINK else ''}) + O4MFanDxe")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("candidate", type=Path)
    parser.add_argument("--verify", action="store_true")
    modes = parser.add_mutually_exclusive_group()
    modes.add_argument("--drag", action="store_true")
    modes.add_argument("--popup", action="store_true")
    modes.add_argument("--launch", action="store_true", help="private form with auto-open and explicit editor action")
    modes.add_argument("--cooling", action="store_true", help="private cooling page with a link to the original mode selector")
    modes.add_argument("--inline", action="store_true", help="original performance dropdown and direct fan action")
    args = parser.parse_args()
    original = args.source.read_bytes()
    require(len(original) == 0x1000000 and sha(original[OUTER:END]) == FV_HASH, "unsupported ROM")
    binary = "O4MFPopupDxe.efi" if args.popup else "O4MFDragDxe.efi" if args.drag else "O4MFanDxe.efi"
    if args.launch:
        binary = "O4MFLaunchDxe.efi"
    if args.cooling:
        binary = "O4MFCoolingDxe.efi"
    if args.inline:
        binary = "O4MFInlineDxe.efi"
    dxe = driver_file((ROOT / "uefi/build" / binary).read_bytes(), args.drag, args.popup, args.launch, args.cooling, args.inline)
    candidate = args.candidate.read_bytes() if args.verify else build(original, dxe)
    verify(original, candidate, dxe)
    if not args.verify:
        with args.candidate.open("xb") as out:
            out.write(candidate)
    print("Input SHA256", sha(original))
    print("Candidate SHA256", sha(candidate))
