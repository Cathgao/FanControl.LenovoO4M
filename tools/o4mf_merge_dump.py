"""Merge a verified local firmware region into two matching chip reads offline."""
from pathlib import Path
from hashlib import sha256
import argparse

START, END = 0xb60000, 0xef0000
REGIONS = {
    "v1": ("O4MKT2EA_v1", "60258c5993d8bbd5b123c04746c22f1a79b5648f3ee4c059cb37e6b68880fb39"),
    "v3": ("O4MKT2EA_v3_drag", "3b6cf4fddca7e1dd1845f57fea083881057d28311a2be530382159fa8613f51c"),
    "v4": ("O4MKT2EA_v4_popup", "46cd81a632926903800b45cb40d44832fb68d2402b8c8db91b7cb72814df701e"),
    "v5": ("O4MKT2EA_v5_launch", "7e46af22501786c408c2f889eba55859ad426c8b143c0e0aa2034c34afff2ec5"),
    "v6": ("O4MKT2EA_v6_cooling", "c25c46ccbdc5d63cfe781730cf50ae68423103725c21b4307ed7125a4478f0fc"),
    "v7": ("O4MKT2EA_v7_inline", "277b287e0cf54e35834557a32d3222402d12730555eeeeed20448ae08246fcd8"),
}


def merge(dump, duplicate, version):
    if len(dump) != 0x1000000 or dump != duplicate:
        raise ValueError("Need two matching 16 MiB chip reads")
    if sha256(dump[START:END]).hexdigest() not in [r[1] for r in REGIONS.values()]:
        raise ValueError("Input region does not match a known build for this board")
    folder, expected = REGIONS[version]
    path = Path(__file__).resolve().parents[1] / "编程器" / folder
    region = (path / f"{version.upper()}_B60000_EEFFFF_390000.bin").read_bytes()
    if len(region) != END-START or sha256(region).hexdigest() != expected:
        raise ValueError("Region verification failed")
    return dump[:START] + region + dump[END:]


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("version", choices=REGIONS, metavar="IMAGE", help="local image ID in REGIONS")
    for name in ("read1", "read2", "output"):
        parser.add_argument(name, type=Path)
    args = parser.parse_args()
    if args.read1.samefile(args.read2):
        parser.error("Supply independent reads")
    source = args.read1.read_bytes()
    data = merge(source, args.read2.read_bytes(), args.version)
    with args.output.open("xb") as out:
        out.write(data)
    if args.output.read_bytes() != data:
        raise IOError("Output readback failed")
    print("SHA256", sha256(data).hexdigest(), "unchanged" if source == data else "region replaced")
