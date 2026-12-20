#!/usr/bin/env python3
"""Silent Fleet test farm: run a sweep of arena sieges on this machine, or as a master over worker nodes.

Standalone (runs every job here):
    python3 tools/farm/farm.py run sweeps/example.sweep --out results.csv
Master that also accepts workers on the home network (still runs jobs itself unless --no-local):
    python3 tools/farm/farm.py run sweeps/example.sweep --out results.csv --listen 0.0.0.0:7070
Worker (another machine, same git commit and data files):
    python3 tools/farm/farm.py worker 192.168.1.20:7070 --temp-max 85

Master that starts its own workers over SSH (each node: a dedicated clone, moved to the master's commit, built, checked
for idle / no llama-server / cool / right commit, then joined; skipped with a reason if not fit):
    python3 tools/farm/farm.py run sweeps/example.sweep --out results.csv --listen 0.0.0.0:7070 --advertise 192.168.1.20 --nodes nodes.cfg
Resume after a crash or reboot (skips jobs already in the file):
    python3 tools/farm/farm.py run sweeps/example.sweep --out results.csv --append
Watch a run (Jared 2026-12-19): the master keeps arena-results/farm-status.json current (and serves a status page on the
home network with --status-port, default 7071: http://<master>:7071). From any terminal on the master:
    python3 tools/farm/farm.py watch          # live progress bar, per-node jobs and temperatures, results so far
    python3 tools/farm/farm.py watch --follow # ... and keep watching the next sweep in a queue
    watch -n2 cat arena-results/farm-status.txt   # the same as plain text (also on the status page, and /json)

Run from silent-fleet/textsim after building (build/arena). Python standard library only.

Each job is one seed of one settings combination. Workers pull jobs one at a time per free slot, so a fast machine
takes more work and a hot or slow one takes less. With --temp-max (hard) and --temp-soft (default hard - 4), a node sheds one
job slot every 10 s at or above soft, two at or above hard, and adds one back after 60 s at soft - 5 or below; still
at or above hard on one slot for 60 s, it reports an error and takes no more jobs. The master refuses a worker whose engine sources or data files differ
(fingerprint check), so results are identical whichever machine ran them. A joining worker also plays one known battle (the golden seed) and must
match the master's output byte for byte, which catches machines that do the math differently (ARM, other compilers or
math libraries). A worker that drops out has its jobs put back in the queue. Every result row is tagged with the node that ran it.
"""
import argparse, glob, hashlib, itertools, json, os, queue, shutil, socket, subprocess, sys, tempfile, threading, time

HERE = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))  # silent-fleet/textsim


NOTE = None   # set by the master: messages also go to the live status


def say(msg):
    print("\n  " + msg, flush=True)
    if NOTE:
        NOTE(msg)


# ---------- sweep files ----------
def parse_seeds(text):
    out = []
    for part in text.replace(" ", "").split(","):
        if "-" in part:
            a, b = part.split("-"); out += list(range(int(a), int(b) + 1))
        elif part:
            out.append(int(part))
    return out


def load_sweep(path):
    """Sweep file lines: key = value; 'show = col, col' (extra result columns in the live status: averaged when numeric,
    else the most common value, per setting combination); 'set VAR = value'; 'vary VAR = a, b, c'; 'vary A+B = a, b' sets A and B to the same value; 'vary A|B = a|b, c|d' varies them in pairs. Lines starting with # are comments."""
    sw = {"engine": "build/arena", "data": "data", "args": "siege 1 10 6", "seed_env": "SIEGE_FIRST", "seeds": "0-15", "set": {}, "vary": {}}
    sw["about"] = []; opening = True
    for raw in open(path):
        if opening and raw.startswith("#"):
            if len(sw["about"]) < 6: sw["about"].append(raw[1:].strip())   # the sweep's opening comments: what it tests
        elif raw.strip():
            opening = False
        line = raw.split("#", 1)[0].strip()
        if not line or "=" not in line:
            continue
        k, v = (x.strip() for x in line.split("=", 1))
        if k.startswith("set "):
            sw["set"][k[4:].strip()] = v
        elif k.startswith("vary "):
            sw["vary"][k[5:].strip()] = [x.strip() for x in v.split(",") if x.strip()]
        else:
            sw[k] = v
    return sw


def job_key(job):
    """Stable id of a job (settings + seed), written in each result row so --append can resume a sweep."""
    k = json.dumps([job["data"], job["engine"], job["args"], sorted(job["env"].items()), job["seed"]])
    return hashlib.sha1(k.encode()).hexdigest()[:12]


def make_jobs(sw):
    keys = list(sw["vary"].keys())
    combos = [dict(zip(keys, vals)) for vals in itertools.product(*[sw["vary"][k] for k in keys])] or [{}]
    jobs = []
    for combo in combos:
        for seed in parse_seeds(sw["seeds"]):
            env = dict(sw["set"])
            for k, v in combo.items():  # 'vary A+B = x, y' sets A and B together; 'vary A|B = x|y, z|w' varies them in pairs
                ks, vs = k.split("|"), v.split("|")
                for kg, vg in zip(ks, vs if len(vs) == len(ks) else [v] * len(ks)):
                    for kk in kg.split("+"): env[kk.strip()] = vg.strip()
            data = env.pop("DATA", sw["data"])  # 'vary DATA = data, /tmp/e_x' sweeps tuning variants
            job = {"id": len(jobs), "seed": seed, "env": env, "data": data, "engine": sw["engine"], "args": sw["args"], "seed_env": sw["seed_env"]}
            job["key"] = job_key(job)
            jobs.append(job)
    return jobs


# ---------- fingerprint: same engine sources and data files = same results ----------
def fingerprint(data_dirs):
    h = hashlib.sha256()
    files = []
    for pat in ("src/**/*", "include/**/*", "tools/arena.cpp", "CMakeLists.txt"):
        files += [f for f in glob.glob(os.path.join(HERE, pat), recursive=True) if os.path.isfile(f)]
    for d in sorted(set(data_dirs)):
        root = d if os.path.isabs(d) else os.path.join(HERE, d)
        files += [f for f in glob.glob(os.path.join(root, "**", "*"), recursive=True) if os.path.isfile(f)]
    for f in sorted(set(files)):
        h.update(os.path.relpath(f, HERE).encode() if f.startswith(HERE) else f.encode())
        h.update(open(f, "rb").read())
    return h.hexdigest()[:16]


# ---------- this machine: cores and temperature ----------
def allowed_cpus(reserve_cores):
    """Hardware threads not belonging to the first `reserve_cores` physical cores (both SMT siblings kept free)."""
    try:
        out = subprocess.run(["lscpu", "-p=CPU,CORE"], capture_output=True, text=True, check=True).stdout
        pairs = [tuple(map(int, l.split(","))) for l in out.splitlines() if l and not l.startswith("#")]
        cores = sorted({c for _, c in pairs})
        reserved = set(cores[:reserve_cores])
        cpus = [cpu for cpu, core in pairs if core not in reserved]
        return cpus or [cpu for cpu, _ in pairs]
    except Exception:
        n = os.cpu_count() or 2
        return list(range(min(n - 1, reserve_cores * 2), n))


def _hwmon():
    """(name, {label: C}, device path) for every hwmon sensor chip; unlabelled inputs are tempN."""
    out = []
    for d in sorted(glob.glob("/sys/class/hwmon/hwmon*")):
        try:
            name = open(os.path.join(d, "name")).read().strip()
        except OSError:
            continue
        temps = {}
        for t in glob.glob(os.path.join(d, "temp*_input")):
            try:
                lab = open(t[:-6] + "_label").read().strip() if os.path.exists(t[:-6] + "_label") else os.path.basename(t)[:-6]
                temps[lab] = int(open(t).read()) / 1000.0
            except (OSError, ValueError):
                pass
        out.append((name, temps, os.path.realpath(os.path.join(d, "device"))))
    return out


def cpu_temp():
    """CPU temperature in C, the same sensor htop and the system monitor show (Jared 2026-12-20): AMD k10temp Tctl
    (else the hottest Tccd), Intel coretemp 'Package id 0' (else hottest core), zenpower Tdie. Matched by name, not index."""
    for name, temps, _ in _hwmon():
        if name == "k10temp" and temps:
            ccd = [v for k, v in temps.items() if k.startswith("Tccd")]
            return temps.get("Tctl", max(ccd) if ccd else max(temps.values()))
        if name == "coretemp" and temps:
            return next((v for k, v in temps.items() if k.startswith("Package")), max(temps.values()))
        if name == "zenpower" and temps:
            return temps.get("Tdie", max(temps.values()))
    return None


def gpu_temps():
    """(edge, junction) of the discrete AMD GPU, the card with the most video memory: edge is what system monitors
    show as 'GPU temperature'; junction is the hottest spot on the chip, usually 15-25 C above edge."""
    best, best_vram = None, -1
    for name, temps, dev in _hwmon():
        if name != "amdgpu" or not temps:
            continue
        try:
            vram = int(open(os.path.join(dev, "mem_info_vram_total")).read())
        except (OSError, ValueError):
            vram = 0
        if vram > best_vram:
            best, best_vram = temps, vram
    if not best:
        return None, None
    return best.get("edge", max(best.values())), best.get("junction")


def health(therm=None):
    """System stats for the progress report (Jared 2026-12-19): CPU and GPU temperature, GPU memory, load, free RAM,
    CPU clock, and this node's job slots. Missing sensors are left out."""
    h = {}
    t = cpu_temp()
    if t is not None:
        h["cpu_c"] = round(t)
    edge, jct = gpu_temps()
    if edge is not None:
        h["gpu_c"] = round(edge)
    if jct is not None:
        h["gpu_hot_c"] = round(jct)
    for card in sorted(glob.glob("/sys/class/drm/card*/device/mem_info_vram_total")):
        try:
            tot = int(open(card).read()); used = int(open(card.replace("_total", "_used")).read())
            if tot > 2 << 30:  # skip small integrated GPUs
                h["vram_gb"] = f"{used / 2**30:.1f}/{tot / 2**30:.0f}"
        except (OSError, ValueError):
            pass
    try:
        h["load"] = round(os.getloadavg()[0], 1)
        mi = dict(l.split(":", 1) for l in open("/proc/meminfo"))
        h["ram_free_gb"] = f"{int(mi['MemAvailable'].split()[0]) / 2**20:.0f}/{int(mi['MemTotal'].split()[0]) / 2**20:.0f}"
        mhz = [float(l.split(":")[1]) for l in open("/proc/cpuinfo") if l.startswith("cpu MHz")]
        if mhz:
            h["cpu_mhz"] = round(sum(mhz) / len(mhz))
    except (OSError, ValueError, KeyError):
        pass
    if therm is not None:
        h["slots"] = f"{therm.running}/{therm.active}" + ("" if therm.active == therm.slots else f" (of {therm.slots})")
        if therm.halted:
            h["THERMAL_ERROR"] = "yes"
    return h


def fmt_health(name, h):
    order = [("cpu_c", "cpu {}C"), ("gpu_c", "gpu {}C"), ("gpu_hot_c", "(hotspot {}C)"), ("vram_gb", "vram {} GB"), ("load", "load {}"), ("ram_free_gb", "ram free {} GB"),
             ("cpu_mhz", "{} MHz"), ("slots", "jobs {}"), ("THERMAL_ERROR", "THERMAL ERROR")]
    parts = [f.format(h[k]) for k, f in order if k in h]
    parts = [p for p in parts if not p.startswith("(hotspot")]
    if "gpu_hot_c" in h and "gpu_c" in h:   # "gpu 66C (hotspot 84C)": edge, as system monitors show it, then the chip's hottest spot
        parts = [p + f" (hotspot {h['gpu_hot_c']}C)" if p.startswith("gpu ") else p for p in parts]
    return f"{name}: " + ", ".join(parts)


class Thermal:
    """Graduated throttle (Jared 2026-12-19: cut cores first, error only if still too hot on one). Every 5 s:
    at or above the soft limit (default hard - 4), run one job fewer (at most every 10 s); at or above the hard limit,
    two fewer. Down to one job and still at or above the hard limit for 60 s: report an error and take no more jobs
    (running jobs finish). Back up one job after 60 s at or below soft - 5. Every step is logged with its temperature."""
    def __init__(self, limit, slots, soft=0, name=""):
        self.limit, self.slots, self.active = limit, slots, slots
        self.name, self.notify = name or socket.gethostname(), None   # notify: a worker forwards its steps to the master
        self.soft = soft or (limit - 4 if limit else 0)
        self.lock, self.peak, self.running, self.halted = threading.Lock(), None, 0, None
        self.cond = threading.Condition(self.lock)
        if limit and slots:
            threading.Thread(target=self._watch, daemon=True).start()

    def _say(self, msg):
        """Every throttle step names its node (Jared 2026-12-20), e.g. "[mb-linux] 86C -> slots 10 -> 8"."""
        msg = f"[{self.name}] {msg}"
        say(msg)
        if self.notify:
            try:
                self.notify(msg)
            except OSError:
                pass

    def _watch(self):
        last_step, hot_since, cool_since = 0.0, None, None
        while self.halted is None:
            time.sleep(5)
            t = cpu_temp()
            if t is None:
                continue
            now = time.time()
            with self.cond:
                self.peak = t if self.peak is None else max(self.peak, t)
                if t >= self.soft:
                    cool_since = None
                    hot_since = (hot_since or now) if t >= self.limit else None
                    if self.active > 1 and now - last_step >= 10:
                        drop = 2 if t >= self.limit else 1
                        old = self.active; self.active = max(1, self.active - drop); last_step = now
                        self._say(f"{t:.0f}C -> slots {old} -> {self.active} (thermal step down; soft {self.soft:.0f}, hard {self.limit:.0f})")
                    elif self.active == 1 and hot_since and now - hot_since >= 60:
                        self.halted = f"CPU still {t:.0f} C (limit {self.limit:.0f} C) on one job slot: taking no more jobs"
                        self._say(f"THERMAL ERROR: {self.halted}")
                elif t <= self.soft - 5:
                    hot_since = None; cool_since = cool_since or now
                    if self.active < self.slots and now - cool_since >= 60 and now - last_step >= 60:
                        old = self.active; self.active += 1; last_step = now; cool_since = now
                        self._say(f"{t:.0f}C -> slots {old} -> {self.active} (cooled, step back up)")
                else:
                    hot_since = cool_since = None
                self.cond.notify_all()

    def acquire(self):
        """Wait for a free slot under the current limit. False once halted."""
        with self.cond:
            while self.halted is None and self.running >= self.active:
                self.cond.wait(5)
            if self.halted is not None:
                return False
            self.running += 1; return True

    def release(self):
        with self.cond:
            self.running -= 1; self.cond.notify_all()


def run_job(job, cpus, replay=None):
    env = dict(os.environ); env.update(job["env"]); env[job["seed_env"]] = str(job["seed"])
    if replay:
        env["ARENA_REPLAY"] = replay   # this battle is also recorded, for the live view in 'farm.py watch'
    fd, path = tempfile.mkstemp(suffix=".csv"); os.close(fd); os.unlink(path)
    env["SF_CSV"] = path
    cmd = ["nice", "-n", "10"]
    if cpus:
        cmd += ["taskset", "-c", ",".join(map(str, cpus))]
    cmd += [os.path.join(HERE, job["engine"]), job["data"] if os.path.isabs(job["data"]) else os.path.join(HERE, job["data"])] + job["args"].split()
    t0 = time.time()
    p = subprocess.run(cmd, env=env, cwd=HERE, capture_output=True, text=True)
    rows = open(path).read().splitlines() if os.path.exists(path) else []
    if os.path.exists(path):
        os.unlink(path)
    if p.returncode != 0 or len(rows) < 2:
        raise RuntimeError(f"exit {p.returncode}: {(p.stdout + p.stderr)[-400:]}")
    return {"header": rows[0], "rows": rows[1:], "secs": time.time() - t0}


# ---------- node pre-check ----------
BUSY_PROCS = ("llama-server", "llama-cli", "ollama")


def node_check(temp_max, max_load, commit):
    """Is this node fit to take jobs? Returns a list of reasons it is not (empty = fit)."""
    why = []
    load = os.getloadavg()[0]
    if load > max_load:
        why.append(f"busy: load {load:.1f} > {max_load}")
    for proc in BUSY_PROCS:
        if subprocess.run(["pgrep", "-x", proc], capture_output=True).returncode == 0:
            why.append(f"busy: {proc} is running")
    t = cpu_temp()
    if temp_max and t is not None and t >= temp_max - 5:
        why.append(f"warm already: CPU {t:.0f} C (limit {temp_max:.0f} C)")
    if commit:
        head = subprocess.run(["git", "rev-parse", "HEAD"], cwd=HERE, capture_output=True, text=True).stdout.strip()
        if not head.startswith(commit) and not commit.startswith(head or "x"):
            why.append(f"wrong code: at {head[:10]}, master at {commit[:10]}")
    return why


def cmd_check(a):
    why = node_check(a.temp_max, a.max_load, a.commit)
    print(json.dumps({"ok": not why, "why": why, "health": health()}))
    sys.exit(0 if not why else 4)


# ---------- nodes started by the master over SSH ----------
def load_nodes(path):
    """nodes.cfg lines: <name> <ssh target> <path to silent-fleet/textsim there> [threads=N] [temp_max=C] [temp_soft=C] [reserve=N] [max_load=L] [toolbox=NAME]
    toolbox=NAME builds inside that toolbox container (hosts like Bazzite/Silverblue with no compiler of their own);
    the binaries then run on the host as usual."""
    nodes = []
    for raw in open(path):
        line = raw.split("#", 1)[0].split()
        if len(line) < 3:
            continue
        n = {"name": line[0], "ssh": line[1], "path": line[2], "threads": 0, "temp_max": 0, "temp_soft": 0, "reserve": 2, "max_load": 1.5, "toolbox": ""}
        for kv in line[3:]:
            k, v = kv.split("=", 1); n[k] = v if k == "toolbox" else float(v) if k in ("temp_max", "temp_soft", "max_load") else int(v)
        nodes.append(n)
    return nodes


def start_node(n, master_addr, commit, log):
    """Update the node's dedicated clone to the master's commit, build, pre-check, then run a worker. The worker
    stops when the master closes (its connection drops, and ssh -tt hangs up the remote process)."""
    q = lambda x: "'" + str(x).replace("'", "'\\''") + "'"
    farm = "python3 tools/farm/farm.py"
    p = str(n["path"])
    where = "~/" + q(p[2:]) if p.startswith("~/") else q(p)   # a quoted ~ is not expanded by the remote shell
    script = " && ".join([
        'export PATH="$HOME/.local/bin:$PATH"',   # user-level tools (pip --user cmake) on hosts like Silverblue
        f"cd {where}",
        f"git fetch -q origin && git checkout -q --detach {commit}",
        (f"toolbox run -c {q(n['toolbox'])} bash -c 'PATH=/usr/bin:$PATH; cmake -S . -B build -DCMAKE_BUILD_TYPE=Release >/dev/null && cmake --build build -j >/dev/null'"
         if n["toolbox"] else "cmake -S . -B build -DCMAKE_BUILD_TYPE=Release >/dev/null && cmake --build build -j >/dev/null"),
        # its own build raises the load: wait up to 3 min for it to settle before giving up (Jared 2026-12-19)
        f"(for i in $(seq 18); do {farm} check --commit {commit} --max-load {n['max_load']}" + (f" --temp-max {n['temp_max']}" if n["temp_max"] else "")
        + " >/dev/null && exit 0; sleep 10; done; " + f"{farm} check --commit {commit} --max-load {n['max_load']}" + (f" --temp-max {n['temp_max']}" if n["temp_max"] else "") + ")",
        f"exec {farm} worker {master_addr} --name {q(n['name'])} --reserve-cores {n['reserve']}" + (f" --threads {n['threads']}" if n["threads"] else "")
        + (f" --temp-max {n['temp_max']}" if n["temp_max"] else "") + (f" --temp-soft {n['temp_soft']}" if n["temp_soft"] else "")])
    say(f"starting node {n['name']} ({n['ssh']})")
    p = subprocess.Popen(["ssh", "-tt", "-o", "BatchMode=yes", n["ssh"], script], stdout=log, stderr=subprocess.STDOUT)

    def watch():
        rc = p.wait()
        if rc == 4:
            say(f"node {n['name']} skipped: failed its pre-check (see {log.name})")
        elif rc not in (0, 255):
            say(f"node {n['name']} stopped with exit {rc} (see {log.name})")
    threading.Thread(target=watch, daemon=True).start()
    return p


# ---------- golden seed: proves a node does the math the same way (chip, compiler, math library) ----------
GOLDEN = {"engine": "build/arena", "data": "data", "args": "siege 1 1 6", "env": {"SIEGE_FIRST": "0", "MIDWAY_EW": "1", "MIDWAY_CONVOY": "near"}}


def golden_hash():
    env = dict(os.environ); env.update(GOLDEN["env"]); env.pop("SF_CSV", None)
    out = subprocess.run([os.path.join(HERE, GOLDEN["engine"]), os.path.join(HERE, GOLDEN["data"])] + GOLDEN["args"].split(),
                         env=env, cwd=HERE, capture_output=True, text=True).stdout
    return hashlib.sha256(out.encode()).hexdigest()[:16]


# ---------- master ----------
class Master:
    def __init__(self, jobs, out, fp):
        self.q, self.out, self.fp = queue.Queue(), out, fp
        self.data_dirs = sorted({j["data"] for j in jobs})
        for j in jobs:
            self.q.put(j)
        self.total, self.done, self.failed = len(jobs), 0, []
        self.lock, self.header, self.by_node, self.secs = threading.Lock(), None, {}, []
        self.slots = 0
        self.t0 = time.time()
        self.finished = threading.Event()
        self.health = {}   # node -> latest stats
        self.sweep, self.therm, self.events, self.about, self.show = "", None, [], [], []   # for the live status (write_status)

    def take(self):
        try:
            return self.q.get_nowait()
        except queue.Empty:
            return None

    def give_back(self, job):
        self.q.put(job)

    def record(self, job, res, node):
        with self.lock:
            new = not os.path.exists(self.out) or os.path.getsize(self.out) == 0
            with open(self.out, "a") as f:
                if new:
                    f.write("node,data,job," + res["header"] + "\n")
                for r in res["rows"]:
                    f.write(f"{node},{job['data']},{job['key']},{r}\n")
                f.flush(); os.fsync(f.fileno())   # each row is safe on disk before the next job
            self.done += 1; self.by_node[node] = self.by_node.get(node, 0) + 1; self.secs.append(res["secs"])
            if self.done == min(8, self.total) and self.total > self.done:   # early estimate, before a long run commits
                el = time.time() - self.t0; left = el / self.done * (self.total - self.done)
                print(f"\n  estimate: about {left / 60:.0f} more minutes for {self.total - self.done} jobs at the current pace" +
                      ("  (LONG RUN: over 10 minutes)" if left > 600 else ""), flush=True)
            self.progress()
            if self.done + len(self.failed) >= self.total:
                self.finished.set()

    def note(self, text):
        self.events = (self.events + [time.strftime("%H:%M:%S") + "  " + text])[-8:]

    def status(self):
        """The live status: progress, nodes, temperatures, results so far (siege rows), recent events."""
        el = time.time() - self.t0; rate = self.done / el if el > 0 else 0
        res, extra, engagement = {}, {}, None
        try:
            import csv
            for r in csv.DictReader(open(self.out)):
                if "winner" not in r: break
                if engagement is None and r.get("ships_d"):
                    engagement = {"defender": r["ships_d"], "attacker": r["ships_a"], "craft_d": r.get("craft_d"), "craft_a": r.get("craft_a")}
                    ck = class_key(r["data"]); used = {x.split(":")[0] for x in (r["ships_d"] + " " + r["ships_a"]).split() if ":" in x}
                    engagement["key"] = {a: ck[a] for a in sorted(used) if a in ck}
                k = r["data"].split("/")[-1] + "  " + "/".join(r.get(c, "") for c in ("cmd_d", "cmd_a", "ew") if r.get(c)) + (f"  pts {r['pts_d']}:{r['pts_a']}" if r.get("pts_a") else "")
                w, n = res.get(k, (0, 0)); res[k] = (w + (r["winner"] == "attacker"), n + 1)
                for c in self.show:
                    if c in r: extra.setdefault(k, {}).setdefault(c, []).append(r[c])
        except (OSError, KeyError):
            pass
        def agg(vals):
            try: return round(sum(float(v) for v in vals) / len(vals), 2)
            except ValueError: return max(set(vals), key=vals.count)
        return {"sweep": self.sweep, "out": self.out, "done": self.done, "total": self.total, "failed": len(self.failed),
                "elapsed_s": round(el), "eta_s": round((self.total - self.done) / rate) if rate > 0 else None,
                "finished": self.finished.is_set(), "by_node": self.by_node, "health": self.health,
                "thermal": {"slots": self.therm.active if self.therm else None, "peak_c": self.therm.peak if self.therm else None,
                            "halted": self.therm.halted if self.therm else None},
                "about": self.about, "engagement": engagement, "show": self.show,
                "results": {k: dict({"att_wins": w, "runs": n}, **{c: agg(v) for c, v in extra.get(k, {}).items()}) for k, (w, n) in sorted(res.items())},
                "events": self.events, "updated": time.strftime("%Y-%m-%d %H:%M:%S")}

    def write_status(self, path):
        st = self.status(); tmp = path + ".tmp"
        with open(tmp, "w") as f: json.dump(st, f, indent=1)
        os.replace(tmp, path)   # readers never see a half-written file
        txt = os.path.splitext(path)[0] + ".txt"   # the same, as text: watch -n2 cat arena-results/farm-status.txt
        with open(txt + ".tmp", "w") as f: f.write(render_status(st) + "\n")
        os.replace(txt + ".tmp", txt)

    def fail(self, job, err, node):
        with self.lock:
            self.note(f"job {job['id']} failed on {node}: {err}")
            self.failed.append((job["id"], node, err)); print(f"\n  job {job['id']} (seed {job['seed']}) failed on {node}: {err}", flush=True)
            if self.done + len(self.failed) >= self.total:
                self.finished.set()

    def progress(self):
        el = time.time() - self.t0
        rate = self.done / el if el > 0 else 0
        eta = (self.total - self.done) / rate if rate > 0 else 0
        nodes = ", ".join(f"{k} {v}" for k, v in sorted(self.by_node.items()))
        print(f"\r  {self.done}/{self.total} done, {el/60:5.1f} min, ~{eta/60:5.1f} min left  [{nodes}]   ", end="", flush=True)

    # one thread per remote worker connection
    def serve(self, conn, addr):
        f = conn.makefile("rw")
        name, inflight = f"{addr[0]}", {}
        try:
            hello = json.loads(f.readline())
            name = hello.get("name", name)
            f.write(json.dumps({"data_dirs": self.data_dirs}) + "\n"); f.flush()   # the worker fingerprints the same files
            hello.update(json.loads(f.readline()))
            if hello.get("fingerprint") != self.fp:
                f.write(json.dumps({"refuse": f"engine/data fingerprint {hello.get('fingerprint')} != master {self.fp}: pull the same commit and data"}) + "\n"); f.flush()
                say(f"refused worker {name}: fingerprint mismatch"); return
            f.write(json.dumps({"golden": True}) + "\n"); f.flush()   # one known battle, compared byte for byte
            g = json.loads(f.readline()).get("golden")
            if g != self.golden:
                f.write(json.dumps({"refuse": f"golden seed differs ({g} != master {self.golden}): this machine computes battles differently"}) + "\n"); f.flush()
                say(f"refused worker {name}: golden seed mismatch ({g} vs {self.golden})"); return
            f.write(json.dumps({"ok": True, "jobs_total": self.total}) + "\n"); f.flush()
            say(f"worker {name} joined ({hello.get('slots')} slots)")
            for line in f:
                msg = json.loads(line)
                if "health" in msg:
                    self.health[name] = msg["health"]
                if "note" in msg:   # a worker's thermal step, already named "[node] ..."
                    say(str(msg["note"])[:200])
                if "want" in msg:
                    job = self.take()
                    if job is None:
                        f.write(json.dumps({"done" if self.finished.is_set() else "wait": True}) + "\n")
                    else:
                        inflight[job["id"]] = job; f.write(json.dumps({"job": job}) + "\n")
                    f.flush()
                elif "result" in msg:
                    job = inflight.pop(msg["result"]); self.record(job, msg, name)
                elif "fail" in msg:
                    job = inflight.pop(msg["fail"]); self.fail(job, msg.get("error", "?"), name)
        except (OSError, ValueError) as e:
            pass
        finally:
            for job in inflight.values():  # dropped out: its unfinished jobs go back in the queue
                self.give_back(job)
            if inflight:
                say(f"worker {name} left; {len(inflight)} job(s) requeued")
            conn.close()


def is_private(ip):
    return ip.startswith(("10.", "192.168.", "127.")) or (ip.startswith("172.") and 16 <= int(ip.split(".")[1]) <= 31)


def cmd_run(a):
    sw = load_sweep(a.sweep)
    jobs = make_jobs(sw)
    fp = fingerprint([j["data"] for j in jobs])
    if os.path.exists(a.out) and not a.append:
        sys.exit(f"{a.out} exists: pass --append to resume it, or choose another --out")
    if a.append and os.path.exists(a.out):   # resume: skip jobs whose rows are already in the file
        import csv
        done = {r.get("job") for r in csv.DictReader(open(a.out))}
        before = len(jobs); jobs = [j for j in jobs if j["key"] not in done]
        print(f"farm: resuming {a.out}: {before - len(jobs)} of {before} jobs already done")
        if not jobs:
            summarize(a.out); return
    m = Master(jobs, a.out, fp)
    cpus = allowed_cpus(a.reserve_cores)
    slots = 0 if a.no_local else (a.threads or len(cpus))
    combos = max(1, len(jobs) // max(1, len(parse_seeds(sw["seeds"]))))
    print(f"farm: {len(jobs)} jobs ({combos} setting combinations x {len(parse_seeds(sw['seeds']))} seeds), fingerprint {fp}")
    print(f"  local: {slots} slots on threads {','.join(map(str, cpus))}" + (f", pausing at {a.temp_max:.0f} C" if a.temp_max else ""))
    if a.listen:
        m.golden = golden_hash()
        print(f"  golden seed {m.golden} (every worker must match it)")
        host, port = a.listen.rsplit(":", 1)
        srv = socket.socket(); srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1); srv.bind((host, int(port))); srv.listen()
        print(f"  listening for workers on {a.listen} (home network only)")

        def accept():
            while not m.finished.is_set():
                try:
                    conn, addr = srv.accept()
                except OSError:
                    return
                if not is_private(addr[0]):
                    conn.close(); continue
                threading.Thread(target=m.serve, args=(conn, addr), daemon=True).start()
        threading.Thread(target=accept, daemon=True).start()
    procs = []
    if a.nodes:
        if not a.listen or not a.advertise:
            sys.exit("--nodes needs --listen and --advertise <this machine's LAN address>")
        commit = subprocess.run(["git", "rev-parse", "HEAD"], cwd=HERE, capture_output=True, text=True).stdout.strip()
        dirty = subprocess.run(["git", "status", "--porcelain", "--", "src", "include", "tools", "data", "CMakeLists.txt"], cwd=HERE, capture_output=True, text=True).stdout.strip()
        if dirty:
            print("  warning: local engine changes are not committed; nodes build the committed code and will be refused if it differs")
        for n in load_nodes(a.nodes):
            log = open(os.path.join(tempfile.gettempdir(), f"farm-node-{n['name']}.log"), "w")
            procs.append(start_node(n, f"{a.advertise}:{a.listen.rsplit(':', 1)[1]}", commit, log))
    node = a.name or socket.gethostname()
    therm = Thermal(a.temp_max, slots, a.temp_soft, node)
    m.sweep, m.therm = os.path.basename(a.sweep), therm
    m.about, m.show = sw.get("about", []), [c.strip() for c in sw.get("show", "").split(",") if c.strip()]
    global NOTE
    NOTE = m.note
    status_path = a.status or os.path.join(HERE, "arena-results", "farm-status.json")
    os.makedirs(os.path.dirname(status_path), exist_ok=True)

    def status_loop():   # the live status file, every 2 s, and once more at the end
        while not m.finished.wait(2):
            try: m.write_status(status_path)
            except OSError: pass
    threading.Thread(target=status_loop, daemon=True).start()
    if a.status_port:
        start_status_page(m, a.status_port)
        print(f"  status page: http://{a.advertise or socket.gethostname()}:{a.status_port}  (home network only)   watch here: python3 tools/farm/farm.py watch")

    if a.health:   # system stats every --health-every seconds (on by default; --no-health turns it off)
        def reporter():
            hlog = a.health_log or (os.path.splitext(a.out)[0] + ".health.csv")
            cols = ["cpu_c", "gpu_c", "vram_gb", "load", "ram_free_gb", "cpu_mhz", "slots", "THERMAL_ERROR"]
            if slots:
                m.health[node] = health(therm)   # a first reading right away, for the live status
            while not m.finished.wait(a.health_every):
                if slots:
                    m.health[node] = health(therm)
                print("\n  health  " + "  |  ".join(fmt_health(k, v) for k, v in sorted(m.health.items())), flush=True)
                new = not os.path.exists(hlog)
                with open(hlog, "a") as hf:   # kept for looking back at a night run
                    if new:
                        hf.write("time,node," + ",".join(c.lower() for c in cols) + "\n")
                    for k, v in sorted(m.health.items()):
                        hf.write(time.strftime("%Y-%m-%d %H:%M:%S") + f",{k}," + ",".join(str(v.get(c, "")) for c in cols) + "\n")
        threading.Thread(target=reporter, daemon=True).start()

    live_dir = os.path.join(os.path.dirname(status_path), "replays"); os.makedirs(live_dir, exist_ok=True)
    live_lock, live_t = threading.Lock(), [0.0]

    def local():
        while True:
            if not therm.acquire():
                return
            job = m.take()
            if job is None:
                therm.release()
                if m.finished.is_set() or not a.listen:
                    return
                time.sleep(2); continue
            live = None
            with live_lock:   # every 30 s or so one local battle is also recorded, so 'watch' always has a recent fight to show
                if time.time() - live_t[0] > 30:
                    live_t[0] = time.time(); live = os.path.join(live_dir, f"live-{threading.get_ident()}.json")
            try:
                m.record(job, run_job(job, cpus, live), node)
                if live and os.path.exists(live):
                    with open(live) as lf: ld = json.load(lf)
                    ld["label"] = " ".join(f"{k.replace('MIDWAY_', '').lower()}={v}" for k, v in sorted(job["env"].items()) if k != "DATA") + f"  data={os.path.basename(job['data'])}  seed {job['seed']}"
                    with open(live + ".tmp", "w") as lf: json.dump(ld, lf)
                    os.replace(live + ".tmp", os.path.join(live_dir, "live.json")); os.unlink(live)
            except Exception as e:
                m.fail(job, str(e), node)
            finally:
                therm.release()
    threads = [threading.Thread(target=local, daemon=True) for _ in range(slots)]
    for t in threads:
        t.start()
    if not slots and not a.listen:
        sys.exit("nothing to run jobs: --no-local needs --listen")
    while not m.finished.wait(5):
        if therm.halted and not a.listen and therm.running == 0:
            print(f"\nfarm: stopped early, {therm.halted}; {m.done}/{m.total} done, results so far in {a.out}"); summarize(a.out); sys.exit(3)
    m.note(f"finished: {m.done}/{m.total}, failed {len(m.failed)}")
    try: m.write_status(status_path)
    except OSError: pass
    for p in procs:   # nodes stop with the master
        if p.poll() is None:
            p.terminate()
    print(f"\nfarm: finished {m.done}/{m.total} in {(time.time() - m.t0)/60:.1f} min; failed {len(m.failed)}; by node: {m.by_node}" +
          (f"; peak CPU {therm.peak:.0f} C here" if therm.peak else ""))
    summarize(a.out)


# ---------- watching a run ----------
def class_key(data_dir):
    """abbrev -> class name, from classes.cfg (for the engagement key in the live status)."""
    key, cur = {}, {}
    try:
        for raw in open(os.path.join(HERE, data_dir, "classes.cfg")):
            line = raw.split("#", 1)[0].strip()
            if line.startswith("["):
                if cur.get("abbrev"): key[cur["abbrev"]] = cur.get("name", "")
                cur = {}
            elif "=" in line:
                k, v = (x.strip() for x in line.split("=", 1)); cur[k] = v
        if cur.get("abbrev"): key[cur["abbrev"]] = cur.get("name", "")
    except OSError:
        pass
    return key


def bar(done, total, width=40):
    f = done / total if total else 0
    return "[" + "#" * int(f * width) + "-" * (width - int(f * width)) + f"] {100 * f:5.1f}%"


def mmss(s):
    return "--:--" if s is None else f"{int(s) // 3600}:{int(s) % 3600 // 60:02d}:{int(s) % 60:02d}"


def render_status(st, color=True):
    lines = [f"Silent Fleet farm  {st['sweep']}   updated {st['updated']}" + ("   FINISHED" if st["finished"] else ""),
             f"{bar(st['done'], st['total'])}  {st['done']}/{st['total']} sieges   elapsed {mmss(st['elapsed_s'])}   left ~{mmss(st['eta_s'])}"
             + (f"   FAILED {st['failed']}" if st["failed"] else "")]
    if st.get("about"): lines[1:1] = ["  " + l for l in st["about"]]
    eg = st.get("engagement")
    if eg:
        n = lambda f: sum(int(x.split(":")[1]) for x in f.split() if ":" in x)
        lines.append(f"engagement (first battle): defender {n(eg['defender'])} ships, {eg.get('craft_d')} craft:  {eg['defender']}")
        lines.append(f"                         attacker {n(eg['attacker'])} ships, {eg.get('craft_a')} craft:  {eg['attacker']}")
        if eg.get("key"):   # Jared 2026-12-19: a key for the type codes
            items = [f"{a} {v}" for a, v in eg["key"].items()]
            lines.append("key: " + ", ".join(items[:7])); lines += ["     " + ", ".join(items[i:i + 7]) for i in range(7, len(items), 7)]
    th = st.get("thermal") or {}
    if th.get("peak_c"): lines.append(f"thermal: peak {th['peak_c']:.0f} C here, {th.get('slots')} job slots" + (f", HALTED: {th['halted']}" if th.get("halted") else ""))
    lines.append("nodes:")
    for n in sorted(set(st["by_node"]) | set(st["health"])):
        lines.append(f"  {n}: {st['by_node'].get(n, 0)} done" + (f"   {fmt_health('', st['health'][n])[2:]}" if n in st["health"] else ""))
    if st["results"]:
        lines.append("attacker wins so far" + (f"  (+ {', '.join(st['show'])})" if st.get("show") else "") + ":")
        for k, v in st["results"].items():
            more = "  ".join(f"{c} {v[c]}" for c in (st.get("show") or []) if c in v)
            lines.append(f"  {k:48s} {v['att_wins']:3d}/{v['runs']:<3d} {100 * v['att_wins'] / v['runs']:5.1f}%" + (f"   {more}" if more else ""))
    if st["events"]:
        lines.append("recent:"); lines += ["  " + e for e in st["events"]]
    return "\n".join(lines)


def cmd_watch(a):
    """Live progress, plus a recent battle from the run playing as ASCII art underneath (Jared 2026-12-19:
    something that shows the work getting done)."""
    path = a.status or os.path.join(HERE, "arena-results", "farm-status.json")
    live = os.path.join(os.path.dirname(path), "replays", "live.json")
    sys.path.insert(0, os.path.join(HERE, "tools", "replay"))
    try:
        from ascii_replay import Battle
    except ImportError:
        Battle = None
    st, st_t, bat, bat_m, fi, label = None, 0, None, 0, 0, ""
    if not a.once: sys.stdout.write("\033[?25l")
    try:
        while True:
            now = time.time()
            if now - st_t >= a.every or st is None:
                st_t = now
                try:
                    st = json.load(open(path))
                except (OSError, ValueError):
                    print(f"\rwaiting for {path} ...", end="", flush=True); time.sleep(2); continue
                if a.once:
                    print(render_status(st)); return
            if Battle and a.battle and os.path.exists(live) and (bat is None or fi >= len(bat.frames) - 1 + 15):
                try:   # a finished replay (held a moment on its last frame) moves on to the newest battle
                    mt = os.path.getmtime(live)
                    if mt != bat_m or bat is None:
                        d = json.load(open(live)); bat, bat_m, fi, label = Battle(d), mt, 0, d.get("label", "")
                    else:
                        fi = 0
                except (OSError, ValueError):
                    pass
            W, H = shutil.get_terminal_size((110, 40))
            top = render_status(st).split("\n")
            if bat:
                keep, inn = [top[0]], False   # compact: title, progress bar, thermal, machines
                for l in top[1:]:
                    if "sieges" in l or l.startswith("thermal"): keep.append(l)
                    elif l == "nodes:": inn = True; keep.append(l)
                    elif inn and l.startswith("  "): keep.append(l[:W])
                    else: inn = False
                mh = max(8, H - len(keep) - 13)
                body = keep + ["", f"\033[2mnow showing a battle from this run: {label}\033[0m"] + bat.lines(min(fi, len(bat.frames) - 1), W, mh, nlog=4)
                fi += 1
            else:
                body = top
            sys.stdout.write("\033[H\033[2J" + "\n".join(body) + "\n"); sys.stdout.flush()
            if st["finished"] and not a.follow and (not bat or fi >= len(bat.frames)):
                return
            time.sleep(0.15 if bat else a.every)
    except KeyboardInterrupt:
        pass
    finally:
        if not a.once: sys.stdout.write("\033[?25h\n"); sys.stdout.flush()


def start_status_page(m, port):
    """A small page on the home network: progress, nodes, temperatures, results so far. Refreshes every 5 s."""
    import html
    from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

    class H(BaseHTTPRequestHandler):
        def log_message(self, *args):
            pass

        def do_GET(self):
            if not is_private(self.client_address[0]):
                self.send_error(403); return
            st = m.status()
            if self.path.startswith("/json"):
                body, ctype = json.dumps(st, indent=1).encode(), "application/json"
            else:
                pct = 100 * st["done"] / st["total"] if st["total"] else 0
                body = ("<!doctype html><meta charset=utf-8><meta name=viewport content='width=device-width'>"
                        "<meta http-equiv=refresh content=5><title>Farm " + html.escape(st["sweep"]) + f" {pct:.0f}%</title>"
                        "<body style='font:14px ui-monospace,monospace;background:#111;color:#ddd;padding:12px'>"
                        f"<div style='background:#333;height:18px;border-radius:4px'><div style='background:#4a9;height:18px;width:{pct:.1f}%;border-radius:4px'></div></div>"
                        "<pre>" + html.escape(render_status(st)) + "</pre>").encode()
                ctype = "text/html; charset=utf-8"
            self.send_response(200); self.send_header("Content-Type", ctype); self.send_header("Content-Length", str(len(body))); self.end_headers()
            self.wfile.write(body)
    try:
        srv = ThreadingHTTPServer(("0.0.0.0", port), H)
    except OSError as e:
        print(f"  status page: port {port} busy (the standing page, farm.py page, shows this run)" if e.errno == 98 else f"  status page not started: {e}"); return
    threading.Thread(target=srv.serve_forever, daemon=True).start()


def ansi_html(text):
    """Terminal colours (the few the watch uses) to HTML spans."""
    import html, re
    css = {"1": "font-weight:bold", "2": "opacity:.55", "91": "color:#ff6b6b", "93": "color:#ffd166", "96": "color:#4fd1ff", "38;5;208": "color:#ff7a45"}
    out, open_ = [], 0
    for part in re.split(r"(\x1b\[[0-9;]*m)", text):
        m = re.fullmatch(r"\x1b\[([0-9;]*)m", part)
        if not m: out.append(html.escape(part)); continue
        if m.group(1) in ("", "0"): out.append("</span>" * open_); open_ = 0
        elif m.group(1) in css: out.append(f"<span style='{css[m.group(1)]}'>"); open_ += 1
    return "".join(out) + "</span>" * open_


def cmd_page(a):
    """A standing page on the home network (Jared 2026-12-20): while a run is going it shows what `watch` shows,
    progress and a battle from the run playing as ASCII art; between runs a quiet pane: no test running, and the
    last run's results. Read-only. Runs as a user service on the master (tools/farm/farm-page.service)."""
    import html
    from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
    path = os.path.join(HERE, "arena-results", "farm-status.json")
    live = os.path.join(HERE, "arena-results", "replays", "live.json")
    sys.path.insert(0, os.path.join(HERE, "tools", "replay"))
    try:
        from ascii_replay import Battle
    except ImportError:
        Battle = None
    cache = {"bat": None, "m": 0, "t0": 0, "label": ""}
    lock = threading.Lock()

    def running(st):
        try:
            return not st["finished"] and time.time() - os.path.getmtime(path) < 60
        except OSError:
            return False

    def frame():
        try:
            st = json.load(open(path))
        except (OSError, ValueError):
            st = None
        if not st or not running(st):
            last = ""
            if st:
                last = (f"last run: {st['sweep']}, " + ("finished" if st["finished"] else "stopped") + f" {st.get('updated', '')}"
                        + f", {st['done']}/{st['total']} sieges in {st['elapsed_s'] // 60} min, {st['failed']} failed\n\n")
                last += "\n".join(l.replace("attacker wins so far", "attacker wins") for l in render_status(st, color=False).split("\n")[1:] if not l.startswith(("[", "thermal", "nodes", "  frodo", "  mb-", "  mbw", "recent", "  0", "  1", "  2")))
            return "idle", ("<div style='font-size:22px;color:#8fd;margin:8px 0 14px'>No test running</div>"
                            "<div style='opacity:.7;margin-bottom:12px'>The machines are idle. This page comes alive on its own when the next run starts.</div>"
                            ""
                            "<pre style='opacity:.8'>" + html.escape(last) + "</pre>"), "Farm: idle"
        top = render_status(st)
        body = top
        with lock:
            if Battle and os.path.exists(live):
                try:
                    mt = os.path.getmtime(live)
                    if mt != cache["m"]:
                        d = json.load(open(live)); cache.update(bat=Battle(d), m=mt, t0=time.time(), label=d.get("label", ""))
                except (OSError, ValueError):
                    pass
            b = cache["bat"]
            if b:
                n = len(b.frames) + 10
                i = min(int(time.time() - cache["t0"]) % n, len(b.frames) - 1)
                body = top + "\n\n\x1b[2mnow showing a battle from this run: " + cache["label"] + "\x1b[0m\n" + "\n".join(b.lines(i, 110, 26, nlog=5))
        pct = 100 * st["done"] / st["total"] if st["total"] else 0
        bar = f"<div style='background:#333;height:18px;border-radius:4px'><div style='background:#4a9;height:18px;width:{pct:.1f}%;border-radius:4px'></div></div>"
        return "run", bar + "<pre>" + ansi_html(body) + "</pre>", f"Farm {pct:.0f}% {st['sweep']}"

    shell = """<!doctype html><meta charset=utf-8><meta name=viewport content='width=device-width'><title>Farm</title>
<style>
body{font:14px ui-monospace,monospace;background:#111;color:#ddd;padding:12px;margin:0}
button{font:inherit;border-radius:4px;padding:5px 12px;cursor:pointer}
#tg{background:#234;color:#8fd;border:1px solid #4a9;margin-bottom:10px}
#w{display:flex;gap:16px;align-items:flex-start}
#v{flex:1 1 0;min-width:0;overflow-x:auto}
#m{display:none;min-width:0;overflow-x:auto}
#m pre{margin:4px 0 0;line-height:1.15}
.open #m{display:block}
.open.idle #m{flex:2 1 0} .open.idle #m pre{font-size:15px}
.open.run #m{flex:0 0 auto;border-left:1px solid #333;padding-left:14px} .open.run #m pre{font-size:10px}
@media (max-width:1100px){#w{flex-direction:column;align-items:stretch} #v,.open #m{flex:none!important} .open.run #m{border-left:0;padding-left:0;border-top:1px solid #333;padding-top:8px}}
#cr{opacity:.55;font-size:12px;margin-top:6px} #pk button{background:#1c1c1c;color:#bbb;border:1px solid #444;padding:3px 9px;margin:0 6px 6px 0;font-size:12px} #pk button.on{background:#234;color:#8fd;border-color:#4a9}
</style>
<button id=tg onclick='tog()'>&#9654; ASCII movies</button>
<div id=w class=idle><div id=v>loading...</div>
<div id=m><div id=pk></div><div id=cr></div><pre id=sw></pre></div></div>
<script>
let es=null,cur='';const W=document.getElementById('w'),V=document.getElementById('v'),P=document.getElementById('sw'),B=document.getElementById('tg'),K=document.getElementById('pk'),C=document.getElementById('cr');
const MV=[['starwars','Star Wars','Star Wars Episode IV by Simon Jansen, streamed live from towel.blinkenlights.nl'],['badapple','Bad Apple!!','from ascii.live'],['nyan','Nyan Cat','from ascii.live'],
 ['donut','Spinning donut','from ascii.live'],['earth','Earth','from ascii.live'],['blackhole','Black hole','from ascii.live'],['spaceship','Spaceship','from ascii.live'],['matrix','Matrix','from ascii.live']];
K.innerHTML=MV.map(m=>`<button id="b_${m[0]}" onclick="play('${m[0]}')">${m[1]}</button>`).join('');
function play(n){if(es){es.close();es=null}cur=n;document.querySelectorAll('#pk button').forEach(b=>b.classList.toggle('on',b.id=='b_'+n));
 const m=MV.find(x=>x[0]==n);C.textContent=m[1]+': '+m[2];P.textContent='connecting...';
 es=new EventSource('/movie/'+n);es.onmessage=e=>{P.textContent=JSON.parse(e.data)};es.addEventListener('end',()=>{if(es){es.close();es=null}P.textContent+='\\n(the end)'})}
function tog(){if(W.classList.contains('open')){if(es){es.close();es=null}W.classList.remove('open');B.innerHTML='&#9654; ASCII movies';return}
 W.classList.add('open');B.innerHTML='&#10005; Close movies';play(cur||'starwars')}
async function t(){try{const r=await fetch('/frame');const j=await r.json();
 W.classList.toggle('run',j.state=='run');W.classList.toggle('idle',j.state!='run');
 if(V.innerHTML!=j.html)V.innerHTML=j.html;document.title=j.title;setTimeout(t,j.state=='run'?1000:5000)}catch(e){setTimeout(t,5000)}}
t()
</script>"""

    movies = {"starwars": ("telnet", "towel.blinkenlights.nl"), "badapple": ("http", "badapple"), "nyan": ("http", "nyan"), "donut": ("http", "donut"),
              "earth": ("http", "earth"), "blackhole": ("http", "blackhole"), "matrix": ("http", "matrix"), "spaceship": ("http", "spaceship")}

    def movie(wfile, name):
        """Relay an ASCII movie to the browser, one frame per event: Star Wars over telnet (towel.blinkenlights.nl),
        the rest from ascii.live. Both draw each frame from the top-left corner (ESC [H)."""
        import socket, re
        kind, where = movies[name]
        if kind == "telnet":
            sk = socket.create_connection((where, 23), timeout=10)
        else:
            sk = socket.create_connection(("ascii.live", 80), timeout=10)
            sk.sendall(f"GET /{where} HTTP/1.1\r\nHost: ascii.live\r\nUser-Agent: curl/8\r\nAccept: */*\r\n\r\n".encode())
        sk.settimeout(30)
        buf = b""
        try:
            while True:
                d = sk.recv(4096)
                if not d:
                    break
                buf += re.sub(rb"\xff[\xfb-\xfe].|\xff[\xf0-\xfa]", b"", d)   # drop telnet option talk
                parts = buf.split(b"\x1b[H")
                buf = parts.pop()
                for f in parts:
                    f = re.sub(rb"\x1b\[[0-9;?]*[A-Za-z]", b"", f).replace(b"\r", b"")
                    if kind == "http" and b"HTTP/1.1" in f[:20]:
                        continue   # the response header
                    if f.strip():
                        wfile.write(b"data: " + json.dumps(f.decode("utf-8", "replace")).encode() + b"\n\n"); wfile.flush()
            wfile.write(b"event: end\ndata: \"\"\n\n"); wfile.flush()
        finally:
            sk.close()

    class H(BaseHTTPRequestHandler):
        def log_message(self, *args):
            pass

        def do_GET(self):
            if not is_private(self.client_address[0]):
                self.send_error(403); return
            if self.path.startswith("/movie/") and self.path[7:] in movies:
                self.send_response(200); self.send_header("Content-Type", "text/event-stream"); self.send_header("Cache-Control", "no-store"); self.end_headers()
                try:
                    movie(self.wfile, self.path[7:])
                except OSError:
                    pass   # the viewer pressed Stop or left, or the far server is down
                return
            if self.path.startswith("/frame"):
                state, h, title = frame(); body, ctype = json.dumps({"state": state, "html": h, "title": title}).encode(), "application/json"
            elif self.path.startswith("/json"):
                try:
                    body = open(path, "rb").read()
                except OSError:
                    body = b"{}"
                ctype = "application/json"
            else:
                body, ctype = shell.encode(), "text/html; charset=utf-8"
            self.send_response(200); self.send_header("Content-Type", ctype); self.send_header("Cache-Control", "no-store")
            if len(body) > 2000 and "gzip" in self.headers.get("Accept-Encoding", ""):
                # Jared's phone got stuck on "loading...": big replies to other machines stalled after ~13 KB (desktop NIC), gzip keeps /frame ~3 KB
                import gzip
                body = gzip.compress(body, 6); self.send_header("Content-Encoding", "gzip")
            self.send_header("Content-Length", str(len(body))); self.end_headers(); self.wfile.write(body)
    srv = ThreadingHTTPServer(("0.0.0.0", a.port), H)
    print(f"farm page on http://0.0.0.0:{a.port} (home network only)", flush=True)
    srv.serve_forever()


def summarize(path):
    """Win counts per setting combination (siege rows)."""
    import csv
    rows = list(csv.DictReader(open(path)))
    if not rows or "winner" not in rows[0]:
        return
    keys = [k for k in ("data", "cmd_d", "cmd_a", "crew_d", "crew_a", "ew", "convoy", "plan", "days", "pts_a") if k in rows[0]]
    groups = {}
    for r in rows:
        groups.setdefault(tuple(r[k] for k in keys), []).append(r)
    print("  " + "  ".join(keys) + "  ->  attacker wins / runs")
    for k, rs in sorted(groups.items()):
        print("  " + "  ".join(k) + f"  ->  {sum(r['winner'] == 'attacker' for r in rs)}/{len(rs)}")


# ---------- worker ----------
def cmd_worker(a):
    host, port = a.master.rsplit(":", 1)
    cpus = allowed_cpus(a.reserve_cores)
    slots = a.threads or len(cpus)
    name = a.name or socket.gethostname()
    therm = Thermal(a.temp_max, slots, a.temp_soft, name)
    for attempt in range(30):   # the master may still be starting (it plays the golden seed first)
        try:
            sock = socket.create_connection((host, int(port))); break
        except OSError:
            if attempt == 29:
                raise
            time.sleep(5)
    f = sock.makefile("rw"); lock = threading.Lock()
    f.write(json.dumps({"name": name, "slots": slots}) + "\n"); f.flush()
    dirs = json.loads(f.readline())["data_dirs"]   # fingerprint the same engine sources and data files the master uses
    f.write(json.dumps({"fingerprint": fingerprint(dirs)}) + "\n"); f.flush()
    resp = json.loads(f.readline())
    if resp.get("golden"):
        print(f"worker {name}: running the golden seed", flush=True)
        f.write(json.dumps({"golden": golden_hash()}) + "\n"); f.flush()
        resp = json.loads(f.readline())
    if "refuse" in resp:
        sys.exit("master refused: " + resp["refuse"])
    print(f"worker {name}: {slots} slots on threads {','.join(map(str, cpus))}" + (f", thermal limit {a.temp_max:.0f} C" if a.temp_max else ", no thermal limit"), flush=True)
    done_flag = threading.Event()
    replies = queue.Queue()

    def note(msg):
        with lock:
            f.write(json.dumps({"note": msg}) + "\n"); f.flush()
    therm.notify = note

    def reader():
        for line in f:
            replies.put(json.loads(line))
        done_flag.set(); replies.put({"done": True})
    threading.Thread(target=reader, daemon=True).start()
    ask = threading.Lock()  # one request/reply at a time on the shared connection
    count = [0]

    def slot():
        while not done_flag.is_set():
            if not therm.acquire():
                return
            with ask:
                with lock:
                    f.write(json.dumps({"want": 1, **({"health": health(therm)} if a.health else {})}) + "\n"); f.flush()
                msg = replies.get()
            if msg.get("done"):
                therm.release(); done_flag.set(); return
            if msg.get("wait"):
                therm.release(); time.sleep(3); continue
            job = msg["job"]
            try:
                res = run_job(job, cpus)
                out = {"result": job["id"], "header": res["header"], "rows": res["rows"], "secs": res["secs"]}
            except Exception as e:
                out = {"fail": job["id"], "error": str(e)}
            with lock:
                f.write(json.dumps(out) + "\n"); f.flush()
            therm.release(); count[0] += 1
    if a.health:
        def reporter():
            while not done_flag.wait(a.health_every):
                h = health(therm)
                print("  health  " + fmt_health(name, h), flush=True)
                try:   # on a timer too, so a busy worker's line at the master doesn't go stale
                    with lock:
                        f.write(json.dumps({"health": h}) + "\n"); f.flush()
                except OSError:
                    return
        threading.Thread(target=reporter, daemon=True).start()
    ts = [threading.Thread(target=slot, daemon=True) for _ in range(slots)]
    for t in ts:
        t.start()
    for t in ts:
        t.join()
    if therm.halted:
        print(f"worker {name}: THERMAL ERROR, {therm.halted}; ran {count[0]} jobs, the rest go back to the master", flush=True)
        sock.close(); sys.exit(3)
    print(f"worker {name}: ran {count[0]} jobs" + (f", peak CPU {therm.peak:.0f} C" if therm.peak else ""))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    r = sub.add_parser("run", help="run a sweep here, optionally as master for workers")
    r.add_argument("sweep"); r.add_argument("--out", required=True); r.add_argument("--append", action="store_true")
    r.add_argument("--listen", help="host:port to accept workers, e.g. 0.0.0.0:7070"); r.add_argument("--no-local", action="store_true")
    r.add_argument("--nodes", help="nodes.cfg: machines the master starts as workers over SSH")
    r.add_argument("--health-log", help="CSV of health reports (default: <out>.health.csv)")
    r.add_argument("--advertise", help="this machine's LAN address, given to nodes started with --nodes")
    r.add_argument("--status", help="live status file (default arena-results/farm-status.json)")
    r.add_argument("--status-port", type=int, default=7071, help="status page port on the home network (0 = off; default 7071)")
    wa = sub.add_parser("watch", help="watch a running sweep: progress bar, nodes, temperatures, results so far")
    wa.add_argument("--status", help="status file (default arena-results/farm-status.json)"); wa.add_argument("--every", type=float, default=2)
    wa.add_argument("--once", action="store_true", help="print once and exit"); wa.add_argument("--no-battle", dest="battle", action="store_false", help="progress only, no live battle"); wa.add_argument("--follow", action="store_true", help="keep watching after the run finishes (for the next one)")
    pg = sub.add_parser("page", help="standing status page: the live watch view during a run, a quiet 'no test running' pane between runs")
    pg.add_argument("--port", type=int, default=7071)
    c = sub.add_parser("check", help="is this node fit to take jobs? (idle, no llama-server, cool, right commit)")
    c.add_argument("--temp-max", type=float, default=0); c.add_argument("--max-load", type=float, default=1.5); c.add_argument("--commit", default="")
    w = sub.add_parser("worker", help="join a master and run its jobs"); w.add_argument("master")
    for p in (r, w):
        p.add_argument("--threads", type=int, default=0, help="job slots (default: all threads left after the reserve)")
        p.add_argument("--reserve-cores", type=int, default=2, help="physical cores kept free for the OS (default 2)")
        p.add_argument("--temp-max", type=float, default=0, help="hard thermal limit in C: shed two job slots at a time above it; still above it on one slot = error, stop")
        p.add_argument("--temp-soft", type=float, default=0, help="soft limit in C where it starts shedding one slot at a time (default: temp-max - 4)")
        p.add_argument("--name", help="node name in the results (default: hostname)")
        p.add_argument("--no-health", dest="health", action="store_false", help="turn off the system stats in progress reports")
        p.add_argument("--health-every", type=float, default=60, help="seconds between system stats reports (default 60)")
    a = ap.parse_args()
    {"run": cmd_run, "worker": cmd_worker, "check": cmd_check, "watch": cmd_watch, "page": cmd_page}[a.cmd](a)


if __name__ == "__main__":
    main()
