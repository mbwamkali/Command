#!/usr/bin/env python3
"""Check the sim service (fleet-scale step 5). Run from silent-fleet/textsim after building:
    python3 tools/service_test.py [build-dir]

1. Two clients join opposite sides of first_contact and give orders over the socket while the clock runs.
2. Fog of war: neither side's frames or feed ever name the other side's ships.
3. Same results: the battle played over the socket is saved as a replay and replayed by the plain console. It must
   end in the identical state (World::stateDigest), and the
   player side's feed must report the same things at the same times from the same ships, line for line.
4. Bad input gets a reasoned refusal, not a crash.
5. The planning-table view (what the Unreal table draws): table frames, menus, crew answers in the plot log.
Python standard library only.
"""
import json, os, socket, subprocess, sys, time

HERE = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
BUILD = os.path.abspath(sys.argv[1]) if len(sys.argv) > 1 else os.path.join(HERE, "build")
SCN = os.path.join(HERE, "data", "scenarios", "first_contact.scn")
fails = []


def check(ok, what):
    print(("  ok    " if ok else "  FAIL  ") + what)
    if not ok:
        fails.append(what)


class Client:
    def __init__(self, port, side, name, view=""):
        self.s = socket.create_connection(("127.0.0.1", port), timeout=10)
        self.buf = b""; self.msgs = []
        hello = {"cmd": "hello", "side": side, "name": name, "feed": 1, "frames": 4}
        if view:
            hello["view"] = view
        self.send(hello)

    def send(self, obj):
        self.s.sendall((json.dumps(obj) + "\n").encode())

    def pump(self, seconds):
        """Read everything that arrives for this long."""
        end = time.time() + seconds
        while time.time() < end:
            self.s.settimeout(max(0.01, end - time.time()))
            try:
                d = self.s.recv(1 << 16)
            except socket.timeout:
                break
            if not d:
                break
            self.buf += d
            while b"\n" in self.buf:
                line, self.buf = self.buf.split(b"\n", 1)
                self.msgs.append(json.loads(line))

    def wait_for(self, typ, seconds=30, pred=lambda m: True):
        end = time.time() + seconds
        seen = len(self.msgs)
        while time.time() < end:
            for m in self.msgs[seen:]:
                if m.get("type") == typ and pred(m):
                    return m
            seen = len(self.msgs)
            self.pump(0.2)
        return None

    def of(self, typ):
        return [m for m in self.msgs if m.get("type") == typ]


def main():
    svc_bin, con_bin = os.path.join(BUILD, "sf-service"), os.path.join(BUILD, "silentfleet")
    replay = os.path.join("/tmp", "sf_service_test.replay")
    svc = subprocess.Popen([svc_bin, SCN, "--port", "0", "--frame-hz", "4"], cwd=HERE, stdout=subprocess.PIPE, text=True)
    try:
        port = int(svc.stdout.readline().strip().rsplit(":", 1)[1])
        a, b = Client(port, 0, "west"), Client(port, 1, "east")
        wa, wb = a.wait_for("welcome", 5), b.wait_for("welcome", 5)
        check(wa is not None and wa["side"] == 0 and "Resolute" in wa["briefing"], "side 0 joins and gets the briefing")
        check(wb is not None and wb["side"] == 1 and wb["briefing"] == "", "side 1 joins (no player briefing for the AI side)")

        # orders before the clock starts, from both sides
        a.send({"cmd": "order", "verb": "move", "unit": "bb1", "x": 14, "y": 3, "intent": "close the carrier"})
        b.send({"cmd": "order", "verb": "move", "unit": "cv1", "x": 32, "y": 8})
        ra, rb = a.wait_for("reply"), b.wait_for("reply")
        check(ra and ra["ok"], "side 0 order over the socket accepted")
        check(rb and rb["ok"], "side 1 order over the socket accepted")
        # bad input
        b.send({"cmd": "order", "verb": "move", "unit": "bb1", "x": 1, "y": 1})
        r = b.wait_for("reply", pred=lambda m: not m["ok"])
        check(r is not None and r["reason"], "ordering the other side's ship is refused with a reason: %s" % (r or {}).get("reason"))
        b.send({"cmd": "exec", "text": "status"})
        r = b.wait_for("reply", pred=lambda m: not m["ok"])
        check(r is not None, "typed commands are refused for the non-player side")
        a.s.sendall(b"this is not json\n")
        r = a.wait_for("reply", pred=lambda m: not m["ok"])
        check(r is not None and "bad message" in r["reason"], "garbage line answered, service still up")

        # run 90 minutes of battle as fast as possible, a typed order part way through
        a.send({"cmd": "clock", "run": 2700})
        a.wait_for("clock", 60, lambda m: m["paused"] and m["t"] >= 2700)
        a.send({"cmd": "exec", "text": "attack bb1 nearest"})
        a.wait_for("reply")
        a.send({"cmd": "exec", "text": "run 45"})
        a.wait_for("clock", 60, lambda m: m["paused"] and m["t"] >= 5400)
        b.pump(0.5)
        a.send({"cmd": "digest"})
        dg = a.wait_for("reply", pred=lambda m: m.get("ok") and len(m.get("text", "")) == 16)
        a.send({"cmd": "save", "path": replay})
        r = a.wait_for("reply", pred=lambda m: "text" in m and "Replay saved" in m["text"])
        check(r is not None, "replay saved over the socket")
        t_end = max(m["t"] for m in a.of("clock"))
        check(abs(t_end - 5400) < 1.5, "clock stopped where asked (t=%s)" % t_end)

        frames_a, frames_b = a.of("frame"), b.of("frame")
        check(len(frames_a) >= 2 and len(frames_b) >= 2, "both sides got frames (%d / %d)" % (len(frames_a), len(frames_b)))
        west = ["Resolute", "Vigil", "Lark", "Marrow"]; east = ["Far Lantern", "Tallow", "Kestrel Line", "Quiet Mercy"]
        txt_a = json.dumps(frames_a) + json.dumps(a.of("event")); txt_b = json.dumps(frames_b) + json.dumps(b.of("event"))
        check(not any(n in txt_a for n in east), "fog of war: side 0 never receives side 1 ship names")
        check(not any(n in txt_b for n in west), "fog of war: side 1 never receives side 0 ship names")
        own_a = {s["callsign"] for f in frames_a for s in f["view"]["ships"]}
        check(own_a <= {"bb1", "aa1", "dd1", "ca1"}, "side 0 frames list only its own ships as ships")

        # same battle when replayed by the plain console
        # Crews word the same moment from a line bank with the reporter's own dice, and replies to typed commands roll those
        # dice too, so compare when and who (the battle), not the wording.
        who = lambda l: l.split(":", 3)[0] + ":" + l.split(":", 3)[1] + ":" + l.split(":", 3)[2] if l.count(":") >= 3 else l
        feed_svc = [who(m["text"]) for m in a.of("event")]
        out = subprocess.run([con_bin, "--replay", replay, "--digest"], cwd=HERE, capture_output=True, text=True, timeout=300).stdout
        feed_rep = [who(l) for l in out.splitlines() if l.startswith("[")]
        check(len(feed_svc) > 5, "the service sent a real feed (%d lines)" % len(feed_svc))
        same = feed_svc == feed_rep[:len(feed_svc)] and len(feed_rep) >= len(feed_svc)
        if not same:
            for i, (x, y) in enumerate(zip(feed_svc, feed_rep)):
                if x != y:
                    print("    first difference at line %d:\n      service: %s\n      replay:  %s" % (i, x, y)); break
        check(same, "replay of the socket battle: same events, same times, same ships (%d lines)" % len(feed_svc))
        rep_dg = [l.split()[1] for l in out.splitlines() if l.startswith("digest ")]
        check(dg is not None and rep_dg and rep_dg[0] == dg["text"],
              "replay ends in the exact same state, every ship to the bit (digest %s / %s)" % ((dg or {}).get("text"), rep_dg[0] if rep_dg else None))
        # the planning-table picture (what the Unreal table draws), menus, and crew answers in its plot log
        t = Client(port, 0, "table", view="table")
        tw = t.wait_for("table", 5)
        check(tw is not None and any(m["own"] and m["label"] == "BB-1" for m in tw["markers"]), "table client gets the table picture (BB-1 marker)")
        check(tw is not None and not any(n in json.dumps(tw) for n in east), "fog of war: the table picture names no enemy ship")
        check(tw is not None and len(tw["log"]) > 0, "table client gets the plot log so far (%d lines)" % len(tw["log"]) if tw else "table log")
        bb = [m["id"] for m in tw["markers"] if m["label"] == "BB-1"][0] if tw else -1
        for scope in ("ship", "unit", "group"):
            t.send({"cmd": "menu", "ship": bb, "scope": scope})
            mm = t.wait_for("menu", 5)
            check(mm is not None and mm["ok"] and len(mm["items"]) > 3, "menu for BB-1 (%s): %s, %d orders" % (scope, (mm or {}).get("title"), len((mm or {}).get("items", []))))
            t.msgs.clear()
        t.send({"cmd": "menu", "ship": 99999})
        mm = t.wait_for("menu", 5)
        check(mm is not None and not mm["ok"], "menu for a ship that isn't ours is refused")
        t.send({"cmd": "exec", "text": "speed bb1 cruise"})
        r = t.wait_for("reply", 5)
        check(r is not None and r["ok"] and "BB-1" in r["text"], "typed order from the table: answer uses the hull number (%s)" % (r or {}).get("text", "").strip())
        t.send({"cmd": "view"})
        tw2 = t.wait_for("table", 5)
        check(tw2 is not None and any("BB-1" in l["text"] for l in tw2["log"]), "the crew's answer lands in the table's plot log")
        t.send({"cmd": "bye"})
        a.send({"cmd": "bye"}); b.send({"cmd": "bye"})
    finally:
        svc.terminate()
        try:
            svc.wait(5)
        except subprocess.TimeoutExpired:
            svc.kill()
    print("\n%s: %d failed" % ("PASS" if not fails else "FAIL", len(fails)))
    sys.exit(1 if fails else 0)


if __name__ == "__main__":
    main()
