#!/usr/bin/env python3
"""Silent Fleet: play a recorded battle as ASCII art in a terminal (Jared 2026-12-19).

    python3 tools/replay/ascii_replay.py [replay.json] [--speed 3] [--from-hour 0]

Record a battle first with the arena:  ARENA_REPLAY=battle.json ./build/arena data siege 1 10 6
Keys: none needed; Ctrl-C quits. Speed = battle hours per 10 seconds (default 3).
"""
import argparse, json, os, shutil, sys, time

CYAN, ORANGE, YEL, DIM, RED, BOLD, RST = "\033[96m", "\033[38;5;208m", "\033[93m", "\033[2m", "\033[91m", "\033[1m", "\033[0m"
GLYPH = {"CV": "=", "CVL": "-", "BB": "A", "CA": "o", "CLAA": "o", "DD": ".", "DDE": ".", "FF": ".", "AE": ",", "AP": ",",
         "SH": "~", "SK": "~", "SA": "~"}

TITLE = r"""
   ____  _ _            _     _____ _           _
  / ___|(_) | ___ _ __ | |_  |  ___| | ___  ___| |_
  \___ \| | |/ _ \ '_ \| __| | |_  | |/ _ \/ _ \ __|
   ___) | | |  __/ | | | |_  |  _| | |  __/  __/ |_
  |____/|_|_|\___|_| |_|\__| |_|   |_|\___|\___|\__|

             {line}
"""

CARRIER = r"""
                 __|__
        _________|___|__________________
   ====|  []  []  []  []  []  []  []   |>====
        \_____________________________/      fleet carrier
"""


def hm(t):
    return f"{int(t // 3600):3d}h {int(t % 3600 // 60):02d}m"


class Battle:
    """A recorded battle, ready to draw frame by frame (also used by 'farm.py watch')."""
    def __init__(self, d):
        self.d, self.ships, self.frames, self.log = d, d["ships"], d["frames"], d["log"]
        X = sorted(s[1] for f in self.frames for s in f[1]) or [0, 1]; Y = sorted(s[2] for f in self.frames for s in f[1]) or [0, 1]
        q = lambda A, p: A[int(p * (len(A) - 1))]
        self.x0, self.x1, self.y0, self.y1 = q(X, .03) - 25, q(X, .97) + 25, q(Y, .03) - 25, q(Y, .97) + 25
        seen = {}
        for i, f in enumerate(self.frames):
            for s in f[1]: seen[s[0]] = (i, s[1], s[2])
        self.deaths = {k: v for k, v in seen.items() if v[0] < len(self.frames) - 1}
        self.tot = {sd: sum(1 for v in self.ships.values() if v[0] == sd and not v[4]) for sd in (0, 1)}

    def lines(self, i, W, mh, nlog=6):
        """The frame as text lines: header, forces, map (mh rows), key, the last nlog reports."""
        ships, f = self.ships, self.frames[i]
        mw = max(40, W - 2)
        grid = [[" "] * mw for _ in range(mh)]; colr = [[""] * mw for _ in range(mh)]
        def put(x, y, ch, c):
            gx = int((x - self.x0) / (self.x1 - self.x0) * (mw - 1)); gy = int((self.y1 - y) / (self.y1 - self.y0) * (mh - 1))
            gx, gy = max(0, min(mw - 1, gx)), max(0, min(mh - 1, gy)); grid[gy][gx] = ch; colr[gy][gx] = c
        for sid, (k, x, y) in self.deaths.items():
            if k < i: put(x, y, "x", DIM + (ORANGE if ships[str(sid)][0] else CYAN))
        for z in f[2]: put(z[1], z[2], "*" if z[3] < 10 else "%", DIM + (ORANGE if z[0] else CYAN))
        stn = None
        for s in f[1]:
            sh = ships.get(str(s[0]))
            if not sh: continue
            if sh[4]: stn = s; continue
            put(s[1], s[2], GLYPH.get(sh[1], "."), (BOLD if sh[1] in ("CV", "BB") else "") + (ORANGE if sh[0] else CYAN))
        if stn: put(stn[1], stn[2], "#", BOLD + CYAN)   # the station on top
        alive = {sd: sum(1 for s in f[1] if ships.get(str(s[0])) and ships[str(s[0])][0] == sd and not ships[str(s[0])][4]) for sd in (0, 1)}
        air = {sd: sum(z[3] for z in f[2] if z[0] == sd) for sd in (0, 1)}
        bar = lambda n, t, c: c + "█" * int(16 * n / max(1, t)) + DIM + "░" * (16 - int(16 * n / max(1, t))) + RST
        o = [f"{BOLD}battle{RST} {YEL}{hm(f[0])}{RST} of {self.d['hours']:.1f} h   "
             + (f"station hull {stn[3]}%  shield {stn[4]}%" if stn else f"{RED}station destroyed{RST}")
             + (f"   {BOLD}{YEL}{self.d['winner'].upper()} WINS{RST}" if i == len(self.frames) - 1 else ""),
             f"{CYAN}defender{RST} {bar(alive[0], self.tot[0], CYAN)} {alive[0]:3d}/{self.tot[0]} ships {air[0]:4d} craft up   "
             f"{ORANGE}attacker{RST} {bar(alive[1], self.tot[1], ORANGE)} {alive[1]:3d}/{self.tot[1]} ships {air[1]:4d} craft up",
             DIM + "+" + "-" * mw + "+" + RST]
        for r in range(mh):
            o.append(DIM + "|" + RST + "".join((colr[r][c] + grid[r][c] + RST) if colr[r][c] else grid[r][c] for c in range(mw)) + DIM + "|" + RST)
        o.append(DIM + "+" + "-" * mw + "+" + RST)
        o.append(DIM + "# station  = carrier  A battleship  o cruiser  . escort  ~ shade  , supply  */% squadron  x lost" + RST)
        for l in [l for l in self.log if l[0] <= f[0] and (l[2] >= 3 or l[3])][-nlog:]:
            c = YEL if l[3] == 1 else RED if l[3] == 2 else (ORANGE if l[1] else CYAN)
            o.append(f"{DIM}{hm(l[0])}{RST} {c}{l[4][:W - 10]}{RST}")
        return o


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("replay", nargs="?", default=os.path.join(os.path.dirname(__file__), "replay.json"))
    ap.add_argument("--speed", type=float, default=3, help="battle hours per 10 seconds")
    ap.add_argument("--from-hour", type=float, default=0)
    ap.add_argument("--no-intro", action="store_true")
    a = ap.parse_args()
    d = json.load(open(a.replay)); b = Battle(d)
    out = sys.stdout.write
    out("\033[?25l")   # hide the cursor
    try:
        if not a.no_intro:
            out("\033[2J\033[H" + YEL + TITLE.format(line=f"Siege of the Outpost:  seed {d['seed']}") + RST + DIM + CARRIER + RST)
            out(f"\n   Attacker: {ORANGE}veteran fleet{RST}      Defender: {CYAN}veteran station{RST}\n"); sys.stdout.flush(); time.sleep(4)
        i = next((k for k, f in enumerate(b.frames) if f[0] >= a.from_hour * 3600), 0)
        per_frame = 10 / (a.speed * 20)   # 20 frames per battle hour
        while i < len(b.frames):
            W, H = shutil.get_terminal_size((100, 32))
            out("\033[H\033[2J" + f"{BOLD}SILENT FLEET{RST}  replay\n" + "\n".join(b.lines(i, W, max(10, H - 14))) + "\n"); sys.stdout.flush()
            time.sleep(per_frame); i += 1
        out(f"\n{BOLD}{YEL}  {d['winner'].upper()} WINS{RST} after {d['hours']:.1f} hours ({d['end']}).\n")
    except KeyboardInterrupt:
        pass
    finally:
        out("\033[?25h" + RST + "\n"); sys.stdout.flush()


if __name__ == "__main__":
    main()
