"""Gun arcs for classes.cfg from the art thread's turning-turret models (designs/game-models/turning/<file>-hull.json).

For each class: gun_arcs / sec_arcs = 36 numbers, the share of the main (secondary) battery that can bear on a target
at relative bearing 0, 10, ... 350 degrees (0 = dead ahead, 90 = starboard beam), from each mount's clear firing
stretches ("fire"). Used by the sim when tuning gun_arcs = 1 (Jared 2026-12-24: guns hold fire when their turret can't
point at the target).   python3 tools/gun_arcs.py <turning folder>   prints the lines to paste.
"""
import json
import math
import os
import sys

FILES = {"bb": "battleship", "ca": "heavy_cruiser", "claa": "aa_cruiser", "cv": "carrier", "cvl": "light_carrier",
         "dd": "destroyer", "dde": "ew_destroyer", "de": "destroyer_escort", "ff": "frigate", "gb": "gunboat",
         "stn": "outpost", "cvt-torp": "corvette_torpedo", "cvt-hunter": "corvette_hunter"}


def bears(mount, brg):
    """True if this mount can fire at relative bearing brg (degrees clockwise from the bow)."""
    fx, fz = mount["forward"][0], mount["forward"][2]
    rest = math.degrees(math.atan2(fz, fx))           # +Z is starboard, so this is clockwise from the bow
    sign = -1.0 if mount["up"][1] >= 0 else 1.0       # angles are positive to port about an upright mount's up
    for lo, hi in mount["fire"]:
        a = lo
        while a <= hi + 1e-9:
            if abs(((rest + sign * a) - brg + 540) % 360 - 180) <= 1.5:
                return True
            a += 1.0
    return False


def arcs(mounts):
    if not mounts:
        return None
    out = []
    for sector in range(36):
        share = 0.0
        samples = [sector * 10 + d for d in range(-4, 5, 2)]
        for b in samples:
            share += sum(1 for m in mounts if bears(m, b % 360)) / len(mounts)
        out.append(share / len(samples))
    return out


def main():
    folder = sys.argv[1]
    for name, key in FILES.items():
        path = os.path.join(folder, name + "-hull.json")
        if not os.path.exists(path):
            continue
        mounts = json.load(open(path))["mounts"]
        main = [m for m in mounts if m["kind"] == "main"]
        sec = [m for m in mounts if m["kind"] == "secondary"]
        # a class whose model has only secondary mounts (carriers, AA cruiser, escort) fires its sim main battery from them
        for cfg, group in (("gun_arcs", main or sec), ("sec_arcs", sec if main else [])):
            a = arcs(group)
            if a:
                print("%s %s = %s" % (key, cfg, " ".join("%.2f" % x for x in a)))


main()
