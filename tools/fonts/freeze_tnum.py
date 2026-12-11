#!/usr/bin/env python3
"""Make tabular digits the default glyphs of a font.

Usage: freeze_tnum.py <in.ttf> <out.ttf>

Rewrites the cmap so U+0030..U+0039 map to the glyphs that the font's `tnum` GSUB feature
substitutes for them (zero.tf ... nine.tf in Barlow). LVGL has no OpenType feature support,
so without this the numbers would shift sideways as values change. Exits non-zero if the ten
resulting advance widths differ.
"""
import sys

from fontTools.ttLib import TTFont


def tnum_map(font):
    gsub = font["GSUB"].table
    lookup_ids = set()
    for rec in gsub.FeatureList.FeatureRecord:
        if rec.FeatureTag == "tnum":
            lookup_ids.update(rec.Feature.LookupListIndex)
    mapping = {}
    for i in sorted(lookup_ids):
        lookup = gsub.LookupList.Lookup[i]
        for sub in lookup.SubTable:
            if lookup.LookupType == 7:  # extension
                sub = sub.ExtSubTable
            if hasattr(sub, "mapping"):
                mapping.update(sub.mapping)
    return mapping


def main():
    if len(sys.argv) != 3:
        print(__doc__, file=sys.stderr)
        return 2
    font = TTFont(sys.argv[1])
    subst = tnum_map(font)
    cmap = font.getBestCmap()
    new = {}
    for cp in range(0x30, 0x3A):
        base = cmap[cp]
        new[cp] = subst.get(base, base)
    widths = {font["hmtx"][g][0] for g in new.values()}
    if len(widths) != 1:
        print(f"digit advances differ: {sorted(widths)}", file=sys.stderr)
        return 1
    for table in font["cmap"].tables:
        if table.isUnicode():
            for cp, g in new.items():
                if cp in table.cmap:
                    table.cmap[cp] = g
    font.save(sys.argv[2])
    print(f"tabular advance {widths.pop()}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
