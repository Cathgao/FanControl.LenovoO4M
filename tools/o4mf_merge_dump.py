"""Merge a verified local firmware region into two matching chip reads offline."""
from pathlib import Path
from hashlib import sha256
import argparse

START, END = 0xb60000, 0xef0000
V7_FV = "d99777ba6d12f515564bf74c58d97052df9ea7d12d9f9b4180ab07deb9083650"
V8_FV = "faf3680c82bece506326f44c4d2abbb68c4bdc9a16a33dae3d96301cb35d509a"
V9_FV = "01982b165568c9b1e867df2a66da1bf978573bc19941acef7dc42d3d5f4ce6f3"
REGIONS = {
    "v1": ("O4MKT2EA_v1", "60258c5993d8bbd5b123c04746c22f1a79b5648f3ee4c059cb37e6b68880fb39"),
    "v3": ("O4MKT2EA_v3_drag", "3b6cf4fddca7e1dd1845f57fea083881057d28311a2be530382159fa8613f51c"),
    "v4": ("O4MKT2EA_v4_popup", "46cd81a632926903800b45cb40d44832fb68d2402b8c8db91b7cb72814df701e"),
    "v5": ("O4MKT2EA_v5_launch", "7e46af22501786c408c2f889eba55859ad426c8b143c0e0aa2034c34afff2ec5"),
    "v6": ("O4MKT2EA_v6_cooling", "c25c46ccbdc5d63cfe781730cf50ae68423103725c21b4307ed7125a4478f0fc"),
    "v7": ("O4MKT2EA_v7_inline", "277b287e0cf54e35834557a32d3222402d12730555eeeeed20448ae08246fcd8"),
    "v8": ("O4MKT2EA_v8_advanced", "961550ba02cfcdf2d5906380cf3421759a63b1b66f661e4cab3d6d39cbfac461"),
    "v9": ("O4MKT2EA", "0c47fc2fb476e7031a025b9cb42e35d1c3385e4a8a155cd66708638a70fa4825"),
}


def merge(dump, duplicate, version, *, reference=None, region=None):
    if len(dump) != 0x1000000 or dump != duplicate:
        raise ValueError("Need two matching 16 MiB chip reads")
    if sha256(dump[START:END]).hexdigest() not in [r[1] for r in REGIONS.values()]:
        raise ValueError("Input region does not match a known build for this board")
    current = sha256(dump[0xa51000:END]).hexdigest()
    if version == "v8" and current not in (V7_FV, V9_FV):
        raise ValueError("V8 requires the verified O4MKT2EA V7 or V9 DXE volume")
    if version == "v9" and current != V8_FV:
        raise ValueError("V9 requires the verified O4MKT2EA V8 DXE volume")
    folder, expected = REGIONS[version]
    if region is not None and reference is not None:
        raise ValueError("Choose a region or a reference, not both")
    if region is None and reference is None:
        path = Path(__file__).resolve().parents[1] / "编程器" / folder
        prefix = folder if version == "v9" else version.upper()
        region = (path / f"{prefix}_B60000_EEFFFF_390000.bin").read_bytes()
    elif reference is not None:
        # Take only the pinned code region, never the reference machine's variables.
        if len(reference) != 0x1000000:
            raise ValueError("Reference must be a 16 MiB dump")
        region = reference[START:END]
    if len(region) != END-START or sha256(region).hexdigest() != expected:
        raise ValueError("Region verification failed")
    return dump[:START] + region + dump[END:]


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("version", choices=REGIONS, metavar="IMAGE", help="local image ID in REGIONS")
    for name in ("read1", "read2", "output"):
        parser.add_argument(name, type=Path)
    inputs = parser.add_mutually_exclusive_group()
    inputs.add_argument("--region", type=Path, help="path to the pinned target region")
    inputs.add_argument("--reference", type=Path,
                        help="extract the pinned target region from a 16 MiB backup")
    args = parser.parse_args()
    if args.read1.samefile(args.read2):
        parser.error("Supply independent reads")
    source = args.read1.read_bytes()
    data = merge(source, args.read2.read_bytes(), args.version,
                 region=args.region.read_bytes() if args.region else None,
                 reference=args.reference.read_bytes() if args.reference else None)
    with args.output.open("xb") as out:
        out.write(data)
    if args.output.read_bytes() != data:
        raise IOError("Output readback failed")
    print("SHA256", sha256(data).hexdigest(), "unchanged" if source == data else "region replaced")
