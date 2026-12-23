#!/usr/bin/env python3
"""Summarize farm sweep CSVs: attacker win rate per setting combination, with counts.

  python3 tools/farm/summarize.py arena-results/farm-exp-ew0.csv [more.csv ...] [--by cmd_d,cmd_a,crew_d,crew_a,ew]
  python3 tools/farm/summarize.py --margins arena-results/farm-exp-ew*.csv     # one setting at a time

Draws count as neither side's win (shown separately). Standard library only.
"""
import argparse
import csv
from collections import defaultdict

SETTINGS = ["cmd_d", "cmd_a", "crew_d", "crew_a", "ew", "convoy", "plan", "days"]


def load(paths):
    rows = []
    for p in paths:
        with open(p) as f:
            rows += list(csv.DictReader(f))
    return rows


def table(rows, keys):
    agg = defaultdict(lambda: [0, 0, 0, 0.0, 0.0])   # attacker wins, defender wins, draws, def lost, att lost
    for r in rows:
        k = tuple(r[c] for c in keys)
        a = agg[k]
        a[0 if r["winner"] == "attacker" else 1 if r["winner"] == "defender" else 2] += 1
        a[3] += float(r["def_lost_pct"]); a[4] += float(r["att_lost_pct"])
    out = []
    for k in sorted(agg):
        aw, dw, dr, dl, al = agg[k]; n = aw + dw + dr
        out.append((k, aw, n, dr, dl / n, al / n))
    return out


def show(rows, keys, title):
    print(f"\n{title}")
    w = [max(len(c), 9) for c in keys]
    print("  " + "  ".join(c.ljust(x) for c, x in zip(keys, w)) + "   att wins     rate  draws  def lost  att lost")
    for k, aw, n, dr, dl, al in table(rows, keys):
        print("  " + "  ".join(v.ljust(x) for v, x in zip(k, w)) + f"   {aw:3d}/{n:<4d}  {100 * aw / n:5.1f}%  {dr:5d}  {dl:7.1f}%  {al:7.1f}%")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("csv", nargs="+")
    ap.add_argument("--by", default="")
    ap.add_argument("--margins", action="store_true")
    a = ap.parse_args()
    rows = load(a.csv)
    vary = [c for c in SETTINGS if len({r[c] for r in rows}) > 1]
    keys = a.by.split(",") if a.by else vary
    print(f"{len(rows)} runs from {', '.join(a.csv)}; settings that vary: {', '.join(vary) or 'none'}")
    if a.margins:
        for c in vary:
            show(rows, [c], f"by {c} (all other settings pooled)")
    else:
        show(rows, keys, "attacker win rate per combination")


if __name__ == "__main__":
    main()
