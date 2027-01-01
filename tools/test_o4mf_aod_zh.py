"""Read the V9 release back, compare against V8, then exercise the V7 fan action."""
import argparse
import re
from pathlib import Path

from o4mf_hii import package
from o4mf_merge_dump import merge, START, END
from o4mf_rom import files, inspect_hii, num, require, unpack
from o4mf_aod_zh import TEXT, FORMS, envelope, is_aod, prepare, verify
from test_o4mf_inline import simulate_inline


def walk(forms):
    pos = 4
    stack = []
    while pos < len(forms):
        n = forms[pos+1] & 127
        require(2 <= n <= len(forms)-pos, "bad IFR length")
        op = forms[pos:pos+n]
        yield op, stack
        if op[0] == 41:
            stack.pop()
        elif op[1] & 128:
            stack.append(op)
        pos += n
    require(not stack, "unclosed scope")


def check_driver(v8, v9):
    old, new = (envelope(f, FORMS) for f in (v8, v9))
    _, _, tables = inspect_hii(bytes(20)+envelope(v9, TEXT)+new+package(0xdf, b""))
    zh = tables["zh-chs"]
    require(zh[2] == "AMD 超频" and "警告" in zh[12] and zh[13:15] == ["不同意","同意"],
            "missing warning or choices")
    # Reconstruct every opcode outside the voltage page, undoing only numeric format bits.
    restored = bytearray()
    original = bytearray()
    for op, parents in walk(old):
        if not any(f[0] == 1 and num(f, 2, 2) == 33 for f in parents):
            original += op
    cycles = decimals = 0
    fields = []
    for op, parents in walk(new):
        page = next((num(f, 2, 2) for f in parents if f[0] == 1), None)
        if page == 33:
            if op[0] in (5,7):
                offset = num(op, 10, 2)
                fields.append(offset)
                if offset in (0xc7,0xd9):
                    require(op[12] & 1 and parents[-1][0] == 25, "editable indication")
                else:
                    require(any(f[0] == 10 for f in parents), "visible voltage write")
            continue
        if op[0] == 7 and page in (0x1c,0x1e):
            require(op[13] & 0x30 == 0x10, "non-decimal editor")
            width = 1 << (op[13] & 3)
            bounds = f"{num(op,14,width)}-{num(op,14+width,width)}"
            require(all(bounds in rows[num(op,4,2)] for rows in tables.values()), "wrong range")
            op = op[:13]+bytes([op[13]+16])+op[14:]
            decimals += 1
        if op[0] == 9 and page == 0x1c:
            token = num(op,2,2)
            if tables["en-US"][token].endswith(" Clk"):
                value = num(op,6,len(op)-6)
                require(zh[token] == f"{value} 周期" and tables["en-US"][token] == f"{value} Clk",
                        "option no longer matches stored value")
                cycles += 1
        restored += op
    require(restored == original and cycles == 461 and decimals == 12, "timing/IFR mismatch")
    require(fields == [0xc7,0xc2,0xc3,0xd9,0xd4,0xd5], "missing voltage fields")
    # Both readouts are unconditionally grayed and both pairs of writes hidden
    # regardless of whether an existing setting is disabled or enabled.
    for start, display, inputs, end in ((0x292,0x29e,0x2c5,0x31c),(0x31c,0x328,0x34f,0x39f)):
        value = bytearray(old[display:inputs])
        value[12] |= 1
        policy = bytes.fromhex("19824602")+value+bytes.fromhex("0a824602")+old[inputs:end]+b"\x29\x02"
        require(new.count(policy) == 1, "bad voltage access policy")
    require(not any(re.search(r"\b[0-9A-F]+h\b", s) for rows in tables.values() for s in rows),
            "residual hex notation")
    print(f"PASS {cycles} timing choices, {decimals} decimal fields, voltage read-only, IFR restored")


def check(source, region=None):
    expected = prepare(source)
    target = merge(source, source, "v9", region=region)
    for bad in (b"", source[START:END]):
        try:
            merge(source, source, "v9", region=bad)
        except ValueError:
            continue
        raise AssertionError("invalid region accepted")
    require(verify(source,target[START:END],expected) == target, "unexpected merge")
    require(merge(target, target, "v8", reference=source) == source, "V8 rollback mismatch")
    for bad in (source[:-1], target):
        try:
            merge(target, target, "v8", reference=bad)
        except ValueError:
            continue
        raise AssertionError("wrong rollback reference accepted")
    drivers = [[f for f in files(unpack(rom)[16:]) if is_aod(f)] for rom in (source,target)]
    require(all(len(group) == 2 for group in drivers), "expected two AMD drivers")
    for before, after in zip(*drivers):
        check_driver(before,after)
    for a,b in [(source,target),(target,target),(source[:-1],source[:-1])]:
        try:
            merge(a,b,"v9")
        except ValueError:
            continue
        raise AssertionError("invalid V8 inputs accepted")
    print("PASS V8 -> V9 -> V8, rejected unequal, wrong version and truncated inputs", flush=True)
    simulate_inline(target)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("v8", type=Path)
    parser.add_argument("--region", type=Path)
    args = parser.parse_args()
    check(args.v8.read_bytes(), args.region.read_bytes() if args.region else None)
