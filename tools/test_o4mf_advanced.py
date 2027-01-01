"""V8 offline regression using a V7 dump and a regenerated V8 region."""
import argparse
from pathlib import Path

from o4mf_merge_dump import merge, START, END
from o4mf_rom import SETUP_GUID, pack_volume, files, num, require, unpack
from o4mf_advanced import prepare, verify
from test_o4mf_inline import simulate_inline


def forms(rom):
    setup, = (f for f in files(unpack(rom)[16:]) if f[:16] == SETUP_GUID)
    offset = setup.index(SETUP_GUID, 24) + 20
    return setup[offset:offset+num(setup, offset, 3)]


def check(source):
    # Offline test only. Never save a full image from a historical backup.
    expected = prepare(source)
    rebuilt = pack_volume(source, expected)
    target = merge(source, source, "v8", reference=rebuilt)
    require(verify(source, target[START:END], expected) == target, "unexpected merge")
    require(merge(target, target, "v7", reference=source) == source, "V7 rollback failed")
    other = bytearray(source)
    other[0xa51000] ^= 1
    for a, b in ((source, target), (source[:-1], source[:-1]), (bytes(len(source)),)*2, (other, other)):
        try:
            merge(a, b, "v8", reference=rebuilt)
        except ValueError:
            continue
        raise AssertionError("invalid input accepted")
    print("PASS V7 -> V8 -> V7, rejected unequal, short and unknown inputs")

    # Reverse the relocation independently, including every option and default.
    old, new = forms(source), forms(target)
    pos = new.index(bytes.fromhex("059150095109ab0001000501"))
    block = bytearray(new[pos:pos+111])
    for idx, off in enumerate([2, 4, 50, 52] + [67+7*i for i in range(6)]):
        token = 2384 + idx + (2 if idx >= 4 else 0)
        require(num(block, off, 2) == token, "wrong token")
        block[off:off+2] = (0x168+idx).to_bytes(2, "little")
    require(block == old[0x2ce1:0x2d50], "changed SSC values, defaults or conditions")
    link = new[pos+111:pos+144]
    require(link[:17] == bytes.fromhex("0f215409550910430000ffff000b000000"), "bad AMD landing page")
    require(new[pos-8:pos] == old[0x2caf:0x2cb7] and new[pos+144:pos+146] == b"\x29\x02",
            "wrong access scope")
    rest = new[4:pos-8] + new[pos+146:]
    require(rest == old[4:0x2ce1]+old[0x2d50:], "unrelated Setup edits")
    print("PASS V7 IFR restored exactly after removing the V8 changes", flush=True)
    simulate_inline(target)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("v7", type=Path)
    check(parser.parse_args().v7.read_bytes())
