"""Test the inline editor offline with the Setup forms from a verified ROM."""
import argparse
import os
from pathlib import Path
import subprocess
import tempfile

from o4mf_rom import ROOT, SETUP_GUID, files, num, require, sha, unpack
from o4mf_merge_dump import START, END, REGIONS, merge


def check(image, previous=None):
    data = image.read_bytes()
    require(len(data) == 0x1000000 and sha(data[START:END]) == REGIONS["v7"][1],
            "unexpected inline editor region")
    if previous:
        old = previous.read_bytes()
        require(sha(old[START:END]) == REGIONS["v5"][1], "expected a private launch form reference dump")
        # Same input twice for this deterministic offline test. Never save the result.
        new = merge(old, old, "v7", reference=data)
        require(new == old[:START] + data[START:END] + old[END:], "region mismatch")
        require(merge(new, new, "v5", reference=old) == old, "reference image round trip failed")
        changed = [i for i in range(0, len(old), 4096) if old[i:i+4096] != new[i:i+4096]]
        print(f"PASS reference round trip, {len(changed)} changed 4 KiB sectors", flush=True)
    simulate_inline(data)


def simulate_inline(data):
    setup, = (f for f in files(unpack(data)[16:]) if f[:16] == SETUP_GUID)
    pos = setup.index(SETUP_GUID, 24) + 20
    forms = setup[pos:pos + num(setup, pos, 3)]
    require(forms[3] == 2, "expected a forms package")
    with tempfile.TemporaryDirectory() as directory:
        path = Path(directory) / "setup-forms.bin"
        path.write_bytes(forms)
        subprocess.run([ROOT / "uefi/build/test_inline.exe"], cwd=ROOT / "uefi",
                       env=dict(os.environ, O4MF_SETUP_FORMS=str(path)), check=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("candidate", type=Path)
    parser.add_argument("--reference", type=Path, help="private launch form readback for offline round trip")
    parser.add_argument("--v5", dest="reference", type=Path, help=argparse.SUPPRESS)
    args = parser.parse_args()
    check(args.candidate, args.reference)
