"""An offline world for scripts/quest-run: loads the runner without `main()`, with a fake clock, Daemon and Client.
Nothing real is touched: the runner's ROOT is a temporary folder, `socket` and `subprocess` raise. See test_quest_rules.py.
The Daemon's own rules that matter here are copied (level_activity.cpp, job_desk.cpp): while a job, Auto Farm or Auto Quest
runs, `move.to` and `payload.cmd` are dropped; job.start and farm.start are refused while a job runs, job.start under Auto Farm."""
import json, math, struct, sys, tempfile, threading, time, types
from pathlib import Path

sys.dont_write_bytecode = True
HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import argparse, fcntl, os, socket, subprocess, tomllib, traceback  # noqa: E401,E402,F401  (loaded before `time` is replaced)
import journal  # noqa: E402

journal.Journal.track = lambda self, where: None  # a real thread otherwise
SOURCE = [(HERE / "quest-run").read_text()]  # the tests of the tests put a mutated one here
CODE = {}
ELEMENTS = HERE.parent / "The Classic PW 1.4.4/data/elements.data"
SPEED, KILL_S, LATENCY = 4.8, 4.0, 0.004


class Halt(BaseException):
    """Ends a simulated thread."""


class Clock:
    """Fake time. Simulated threads run one at a time, always the one that wakes first: the same run every time."""

    def __init__(self):
        self.now, self.tasks, self.hooks, self.over, self.n = 1_800_000_000.0, {}, [], "", 0
        self.owed = 0.0

    def time(self):
        return self.now

    def _to(self, t):
        dt = t - self.now
        while dt > 0:
            step = min(dt, 0.25)
            self.now += step
            dt -= step
            self.owed += step
            if self.owed >= 0.05:  # the world moves in steps of 50 to 300 ms
                owed, self.owed = self.owed, 0.0
                for h in self.hooks:
                    h(owed)
        self.now = max(self.now, t)

    def sleep(self, dt):
        me = self.tasks.get(threading.get_ident())
        if not me:
            return self._to(self.now + dt)
        if self.over:
            raise Halt
        self.n += 1
        me.wake = (self.now + dt, self.n)
        self._next(me)

    def _next(self, me=None):
        t = min((t for t in self.tasks.values() if not t.end), key=lambda t: t.wake)
        self._to(t.wake[0])
        if self.now > self.limit:
            self.over = "limit"
        elif self.until and self.until():
            self.over = "until"
        if self.over:
            self.done.release()
        elif t is not me:
            t.gate.release()
        else:
            return
        if me:
            me.gate.acquire()
            if self.over:
                raise Halt

    def spawn(self, fn, main=False):
        t = types.SimpleNamespace(gate=threading.Semaphore(0), end=False, main=main, error=None, value=None)

        def body():
            t.gate.acquire()
            try:
                if not self.over:
                    t.value = fn()
            except Halt:
                pass
            except SystemExit as e:
                t.value = f"exit {e.code}"
            except BaseException as e:
                t.error = e
            t.end = True
            if not self.over:
                if all(x.end for x in self.tasks.values() if x.main):
                    self.over = "done"
                    self.done.release()
                else:
                    self._next()
        t.thread = threading.Thread(target=body, daemon=True)
        t.thread.start()
        self.n += 1
        t.wake = (self.now, self.n)
        self.tasks[t.thread.ident] = t
        return t

    def run(self, *mains, until=None, limit=7200):
        """`mains`: (character, function). Ends when all of them have, or at `until`, or after `limit` s. Their results."""
        self.over, self.until, self.limit, self.done = "", until, self.now + limit, threading.Semaphore(0)
        out = []
        for c, fn in mains:
            t = self.spawn(fn, True)
            c.thread = t.thread
            out.append(t)
        self._next()
        if not self.done.acquire(timeout=60):
            raise RuntimeError("the simulation hangs")
        for t in list(self.tasks.values()):
            t.gate.release()
            t.thread.join(5)
        self.tasks.clear()
        for t in out:
            if t.error:
                raise t.error
        return [t.value for t in out]


class Mob:
    def __init__(self, id, tid, x, z, dmg=2.0, respawn=0.0):
        self.id, self.tid, self.pos, self.home, self.dmg, self.respawn = id, tid, (x, z), (x, z), dmg, respawn
        self.alive, self.on, self.back = True, None, 0.0


def step(id, method=3, to=0, kill=None, item=None):
    """A step of a quest: 1 kill, 2 bring `item` (id, count), 3 talk; `to`: the NPC it is handed in to."""
    return {"id": id, "method": method, "to": to, "kill": kill or {}, "item": item}


class World:
    def __init__(self):
        self.tmp = tempfile.TemporaryDirectory(prefix="quest-sim-")
        self.root, self.clock = Path(self.tmp.name), Clock()
        for d in ("scripts", "re", "core/game/data", "runs/shared", "runs/account-1", "runs/account-3"):
            (self.root / d).mkdir(parents=True)
        for f in ("re/symbols.toml", "core/game/data/mines.tsv"):
            (self.root / f).write_bytes((HERE.parent / f).read_bytes())
        self.npcs, self.mobs, self.quests, self.waypoints, self.herbs, self.chars, self.mem = {}, [], {}, [], [], [], {}
        self.loads = {}  # NPC -> when it appears
        self.clock.hooks.append(self.tick)

    def close(self):
        self.tmp.cleanup()

    def npc(self, tid, x, z):
        self.npcs[tid] = (x, z)

    def pack_of(self, tid, n, x, z, **kw):
        new = [Mob(1000 + len(self.mobs) + k, tid, x + 5 * k, z, **kw) for k in range(n)]
        self.mobs += new
        return new

    def quest(self, id, giver, *steps, level=(1, 0), windows=0, again=False, cls=()):
        """Written as the Client's template tree too, so info, ranks, wanted and timed read it for real."""
        self.quests[id] = {"giver": giver, "steps": steps, "again": again, "min": level[0], "max": level[1]}
        fields = SYM["structs"]["task_template"]["fields"]

        def put(tid, **what):
            at = self.template(tid)
            for k, v in what.items():
                o = {"next": 0x558, "child": 0x55C, "windows": 0x6D}.get(k) or fields[k]["offset"]
                self.poke(at + o, struct.pack("<I", v) if k != "retake_done" else bytes([v]))
            return at
        at = put(id, id=id, giver_npc=giver, level_min=level[0], level_max=level[1], windows=windows, retake_done=int(again),
                 child=self.template(steps[0]["id"]))
        self.poke(at + fields["name"]["offset"], f"quest {id}\0".encode("utf-16le"))
        self.poke(at + 0x204, struct.pack(f"<{1 + len(cls)}I", len(cls), *cls))
        for k, s in enumerate(steps):
            more = {}
            if s["item"]:
                self.poke(self.template(s["id"]) + 0x1000, struct.pack("<IBI", s["item"][0], 0, s["item"][1]))
                more = {"item_count": 1, "items": self.template(s["id"]) + 0x1000}
            put(s["id"], id=s["id"], next=self.template(steps[k + 1]["id"]) if k + 1 < len(steps) else 0, **more)

    def template(self, tid):
        return 0x10000000 + tid * 0x2000

    def poke(self, at, data):
        for i, b in enumerate(data):
            self.mem[at + i] = b

    def tick(self, dt):
        for m in self.mobs:
            if not m.alive and m.respawn and self.clock.now > m.back:
                m.alive, m.on, m.pos = True, None, m.home
        for c in self.chars:
            c.tick(dt)

    def pair(self, account, /, **what):
        """Writes the side of a scripted partner."""
        d = {"n": 0, "saw": 0, "t": self.clock.now, "quest": 0, "rank": -1, "stage": 0, "pos": None, "dead": False, "over": [], "open": [], "begun": []}
        (self.root / f"runs/shared/pair-{account}.json").write_text(json.dumps({**d, **what}))

    def keep_pair(self, account, /, **what):
        """The same, kept fresh while time passes; the returned dict can be changed."""
        last = []

        def write(dt):
            if not last or last[0] != what or self.clock.now - last[1] > 1:
                last[:] = dict(what), self.clock.now
                self.pair(account, **what)
        write(0)
        self.clock.hooks.append(write)
        return what


SYM = tomllib.loads((HERE.parent / "re/symbols.toml").read_text())


class Forbidden:
    """Stands for socket and subprocess."""
    TimeoutExpired = subprocess.TimeoutExpired
    STDOUT = PIPE = None

    def __getattr__(self, k):
        raise AssertionError(f"the runner reached for the real world: {k}")


class Runner:
    """The module's own globals as attributes: setting one replaces it for the runner too."""

    def __init__(self, names):
        self.__dict__ = names


class Char:
    """One character, its Daemon, and the runner that plays it (`c.q.<function>`)."""

    def __init__(self, world, account=1, partner=0, args=(), pos=(0.0, 0.0), wings=False):
        self.wings = wings  # flies (class 7); its flights are not simulated
        self.w, self.account, self.clock = world, account, world.clock
        self.x, self.z, self.y, self.ground, self.env = *pos, 200.0, 200.0, 0
        self.hp = self.max_hp = 1000.0
        self.regen = 3.0
        self.level, self.exp, self.points = 19, 1000, 0  # 20: the runner goes for its horse
        self.stats = {"str": 70, "agi": 16, "int": 5, "vit": 30}
        self.dead_until, self.riding, self.challenge, self.stuck, self.moved_at = 0.0, False, False, False, 0.0
        self.gold, self.teleporter = 10**6, None  # (fee, metres to the first teleporter)
        self.winged = False  # a flyer is worn
        self.sky, self.searching = set(), 0.0  # quests whose giver is on an island in the sky; until when no way is found
        self.boxed = False  # every trip by land ends blocked where it began
        self.unreachable = False  # the search ended: no way by land
        self.fence, self.pressed, self.back = None, 0.0, 0.0  # (x, z, r): nothing gets nearer than r to that place
        self.detour = 0.0  # metres its trips go round before they come nearer
        self.job, self.jobs, self.farm, self.auto, self.goal, self.foe, self.kill_at = None, 0, None, False, None, None, 0.0
        self.bags, self.worn = {}, {}  # slot -> [tid, count]; equipment slot -> tid
        self.active, self.finished, self.offered, self.refuses = {}, [], [], set()
        self.look, self.lag, self.seen = 0.0, 0.1, []
        self.casting = self.gathering = None
        self.gather_s, self.gathers, self.stone_ok = 30.0, True, True
        self.sent, self.dropped, self.asked, self.lines, self.cli = [], [], [], [], {}
        self.swap_finger, self.seq, self.thread = 9, 0, threading.current_thread()
        world.chars.append(self)
        self.load(partner, args)

    # ---- the runner
    def load(self, partner, args):
        src = SOURCE[0]
        if src not in CODE:
            CODE[src] = compile(src[:src.rindex("\nmain()")] + "\n", str(HERE / "quest-run"), "exec")
        run = self.w.root / f"runs/account-{self.account}"
        (run / "coord_data.txt").write_text("".join(f"{t} world {x} 200 {z}\n" for t, (x, z) in self.w.npcs.items()))
        argv = ["quest-run", "--account", str(self.account), *(("--cls", "7", "--ride") if self.wings else ("--cls", "4", "--walk", "--fast")), "--stones", "--points", *map(str, args)]
        q = {"__file__": str(self.w.root / "scripts/quest-run"), "__name__": "quest_run", "print": lambda *a, **k: None}
        clock = types.SimpleNamespace(time=self.clock.time, sleep=self.clock.sleep, localtime=time.localtime,
                                      strftime=lambda f, t=None: time.strftime(f, t or time.localtime(self.clock.now)))
        old = sys.argv, sys.path[:], sys.modules["time"]
        try:
            sys.argv, sys.modules["time"] = argv + (["--partner", str(partner)] if partner else []), clock
            exec(CODE[src], q)
        finally:
            sys.argv, sys.path[:], sys.modules["time"] = old
        self.q = Runner(q)
        assert q["ROOT"] == self.w.root.resolve() and str(q["RUN"]).startswith(str(self.w.root.resolve()))
        q["J"].clock, q["J"].since = self.clock.time, self.clock.now
        real_log = q["log"]
        q.update(D=self, Link=lambda: self, socket=Forbidden(), subprocess=Forbidden(), template=lambda t: self.w.template(t) if self.known(t) else 0,
                 bag=self.bag, pack=lambda f: dict(self.worn) if f == 0xF9C else {k: v[0] for k, v in self.bags.items()},
                 main_slot=lambda t: next((k for k, v in self.bags.items() if v[0] == t), None), npcs=self.loaded, plants=self.loaded_plants,
                 surface=lambda p, top: (self.ground, 1.0), flies=lambda t: False, cli=self.tcg, study=lambda: None,
                 log=lambda *a: (self.lines.append(" ".join(map(str, a))), real_log(*a))[1],
                 os=types.SimpleNamespace(_exit=lambda n: (_ for _ in ()).throw(AssertionError("os._exit"))),
                 threading=types.SimpleNamespace(current_thread=threading.current_thread, main_thread=lambda: self.thread, Thread=self.start_thread))
        for name in ("GEAR", "RINGS", "TRINKETS"):
            q[name][0] = (0,) * 7  # filled: nothing is read from the 48 MB of game data

    def known(self, t):
        return t in self.w.quests or any(s["id"] == t for q in self.w.quests.values() for s in q["steps"])

    def start_thread(self, target, daemon):
        run = lambda: target.__name__ == "stall_watch" and self.clock.spawn(target)
        return types.SimpleNamespace(start=run)

    def play(self, root, choice=0):
        """`play` the way `main` calls it."""
        self.q.J.begin(root, "x", self.level, self.exp)
        try:
            return self.q.play(root, choice, self.q.info(root))
        finally:
            self.q.J.end("over")

    def watched(self, fn, limit=7200, until=None):
        """fn() with the stall watch beside it."""
        self.clock.spawn(self.q.stall_watch)
        return self.clock.run((self, fn), limit=limit, until=until)[0]

    def said(self, text):
        return [x for x in self.lines if text in x]

    def verbs(self, verb):
        return [x for t, x in self.sent if x[0] == verb]

    def orders(self, what):
        return [kw for t, k, kw in self.asked if k == what]

    # ---- the bag
    def give(self, tid, n=1):
        for v in self.bags.values():
            if v[0] == tid:
                v[1] += n
                return
        self.bags[next(i for i in range(99) if i not in self.bags)] = [tid, n]

    def take(self, tid, n=1):
        for k, v in list(self.bags.items()):
            if v[0] == tid:
                v[1] -= n
                if v[1] <= 0:
                    del self.bags[k]

    def bag(self, tid):
        return sum(v[1] for v in self.bags.values() if v[0] == tid)

    # ---- what is loaded around
    def near(self, p, r=100):
        return math.dist(p, (self.x, self.z)) < r

    def loaded(self, tids):
        out = [(t, *p) for t, p in self.w.npcs.items() if t in tids and self.near(p) and self.clock.now >= self.w.loads.get(t, 0)]
        out += [(m.id, *m.pos) for m in self.w.mobs if m.alive and m.tid in tids and self.near(m.pos)]
        for n in out:
            self.q.HEIGHT[n[0]] = 200.0
        return out

    def loaded_plants(self, wanted=None):
        return [h for h in [(k, tid, x, 200.0, z) for k, (tid, x, z) in enumerate(self.w.herbs) if self.near((x, z))] if h[1] == wanted or h[1] not in self.q.COMMON]

    # ---- the Daemon
    @property
    def busy(self):
        return bool(self.job or self.farm is not None or self.auto)

    def ask(self, what, want=None, /, **kw):
        self.clock.sleep(LATENCY)
        if what in ("job.start", "job.status"):  # the real one waits for ever for an answer of another type (both WBs, 2026-12-25)
            assert want == ("dry_run" if kw.get("dry_run") else "job"), f"{what} answers another type than {want}"
        if what not in ("status", "quest.list", "job.status"):
            self.asked.append((self.clock.now, what, kw))
        return getattr(self, "on_" + what.replace(".", "_"))(**kw)

    def on_status(self):
        if self.clock.now >= self.look:  # LevelKit::seeAttackers looks every 5 ticks
            self.look, self.seen = self.clock.now + self.lag, self.attackers()
        v = {"hp": int(self.hp), "max_hp": self.max_hp, "mp": 100, "max_mp": 100, "dead": self.hp <= 0}
        on = self.busy and not self.job
        return {"status": {
            "position": [self.x, self.y, self.z], "vitals": v, "session": {"ready": True}, "challenge": {"active": self.challenge},
            "character": {"level": self.level, "exp": self.exp, "points": self.points, **self.stats},
            "motion": {"env": self.env, "mode": 0, "ground": self.ground}, "mount": {"riding": self.riding}, "nav": {"status": 1} if self.job else {},
            "farm": {"phase": "fighting" if self.foe else "seeking" if on else "stopped", "target": self.foe and self.foe.id},
            "attackers": [{"id": m.id, "tid": m.tid, "distance_m": math.dist(m.pos, (self.x, self.z))} for m in self.seen],
            "executor_last": {"seq": self.seq, "result": ""}, "inventory": {"free": 40 - len(self.bags)}, "pointers": {"host": 0, "world": 0}}}

    def on_mem_read(self, addr, len):
        return {"hex": bytes(self.w.mem.get(addr + i, 0) for i in range(len)).hex()}

    def on_move_to(self, x, z):
        if self.busy:
            self.dropped.append(("move.to", x, z))
        else:
            self.goal = (x, z)
        return {}

    def on_job_start(self, kind, x=0.0, z=0.0, to=None, dry_run=False, **how):
        if kind == "teleport":
            if not self.teleporter:
                return {"error": "no teleport route worth it"}
            fee, far = self.teleporter
            hop = {"map": ((self.x + far) / 10 + 400, self.z / 10 + 550)}
            if dry_run:
                return {"what": {"fee": fee, "route": {"hops": [hop]}}}
            self.gold -= fee
            _, self.x, self.z = self.w.waypoints[to]
            self.last_job = {"id": 0, "state": "running", "reason": ""}
            return {"job": {"id": 0, "state": "running", "reason": ""}}
        if self.clock.now < self.searching:
            return {"error": "searching for a way there: ask again in some seconds"}
        if self.unreachable:
            return {"error": "unreachable"}
        if self.job:
            return {"error": "a job is running: tcg stop ends it"}
        if self.farm is not None:
            return {"error": "Auto Farm is running: tcg stop ends it"}
        self.jobs += 1
        if self.boxed:
            self.last_job = {"id": self.jobs, "state": "failed", "reason": "blocked"}
            return {"job": dict(self.last_job)}
        self.job, self.last_job = (x, z), {"id": self.jobs, "state": "running", "reason": ""}
        return {"job": dict(self.last_job)}

    def on_char_state(self):
        return {"gold": self.gold, "equipment": [{"slot": 12, "item": 63668}] if self.winged else []}

    def on_job_status(self):
        return {"job": dict(self.last_job)}

    def on_job_stop(self):
        if self.job:
            self.last_job.update(state="failed", reason="stopped")
        self.job, self.farm, self.auto, self.goal = None, None, False, None
        return {}

    def on_farm_start(self, here=False, monsters=()):
        if self.job:
            return {"error": "a job is running: tcg stop ends it"}
        self.farm = set(monsters)
        return {}

    def on_farm_stop(self):
        self.farm, self.foe = None, None
        return {}

    def on_quest_only(self, tasks=()):
        self.only = list(tasks)
        return {}

    def on_quest_start(self):
        self.hunted = getattr(self, "only", [])
        self.auto, self.farm = True, None
        return {}

    def on_quest_stop(self):
        self.auto = False
        self.foe = self.foe if self.farm is not None else None
        return {}

    def on_quest_list(self):
        out = []
        for root, a in self.active.items():
            s = self.w.quests[root]["steps"][a["at"]]
            out.append({"id": root, "parent": -1, "child": len(out) + 1, "method": 0, "deliver_npc": 0, "monsters": []})
            kills = [{"tid": t, "wanted": n, "killed": a["killed"].get(t, 0), "drop_item": 0, "drop_wanted": 0} for t, n in s["kill"].items()]
            out.append({"id": s["id"], "parent": len(out) - 1, "child": -1, "method": s["method"], "deliver_npc": s["to"], "monsters": kills})
        return {"active": out, "finished": list(self.finished)}

    def on_quest_why(self, task):
        return {"state": "ok", "reasons": [], "steps": [], "giver": {"way": "unreachable"} if task in self.sky else {}}

    def on_quest_suggest(self, **kw):
        ids = [*self.active, *(t for t in self.offered if t not in self.active and t not in self.finished)]
        return {"order": [{"task": t, "active": t in self.active, "stops": []} for t in ids]}

    def on_teleport_list(self):
        return {"waypoints": [{"name": n, "index": i, "map": (x / 10 + 400, z / 10 + 550)} for i, (n, x, z) in enumerate(self.w.waypoints)]}

    def tcg(self, *args, timeout=60):
        self.clock.sleep(0.3)
        self.asked.append((self.clock.now, "cli", args))
        got = self.cli.get(args[0], {})
        return got(*args) if callable(got) else got

    # ---- the Payload
    def on_payload_cmd(self, line):
        verb, *w = line.split("\t")
        if self.busy:
            self.dropped.append((verb, *w))
            return {}
        self.sent.append((self.clock.now, (verb, *w)))
        self.seq += 1
        getattr(self, "do_" + verb, lambda *w: None)(*w)
        return {}

    def do_dismount(self):
        self.riding = False

    def do_stop(self):
        self.goal = None

    def do_points(self, vit, int_, st, agi):
        for k, n in zip(("vit", "int", "str", "agi"), (vit, int_, st, agi)):
            self.stats[k] += int(n)
            self.points -= int(n)

    def do_useitem(self, slot):
        tid = self.bags.pop(int(slot))[0]
        kind = self.q.RINGS.get(tid), self.q.TRINKETS.get(tid), self.q.GEAR.get(tid)
        place = next((k for k in (9, 10) if k not in self.worn), self.swap_finger) if kind[0] else (kind[1] or kind[2])[0]
        old, self.worn[place] = self.worn.get(place), tid
        if old:
            self.give(old)

    def do_stone(self, slot, tid, index):
        self.casting = (self.clock.now + 6, int(index), self.riding)

    def do_gather(self, key):
        self.gathering = (self.clock.now + self.gather_s, int(key), (self.x, self.z), self.riding)

    def do_npchello(self, npc):
        self.talks = int(npc) if self.near(self.w.npcs.get(int(npc), (1e9, 0)), 5.5) and self.clock.now - self.moved_at > 0.3 else 0

    def do_taskaccept(self, root):
        root = int(root)
        q = self.w.quests.get(root)
        if q and self.talks == q["giver"] and root not in self.refuses and root not in self.active:
            self.active[root] = {"at": 0, "killed": {}}

    def do_taskreturn(self, step, choice):
        for root, a in list(self.active.items()):
            s = self.w.quests[root]["steps"][a["at"]]
            if s["id"] == int(step) and self.talks == s["to"] and s["id"] not in self.refuses and self.counted(s, a):
                if s["item"]:
                    self.take(*s["item"])
                a["at"], a["killed"] = a["at"] + 1, {}
                if a["at"] == len(self.w.quests[root]["steps"]):
                    del self.active[root]
                    self.exp += 100
                    if not self.w.quests[root]["again"]:
                        self.finished.append(root)

    def counted(self, s, a):
        return all(a["killed"].get(t, 0) >= n for t, n in s["kill"].items()) and (not s["item"] or self.bag(s["item"][0]) >= s["item"][1])

    # ---- the Client's time
    def attackers(self):
        return [m for m in self.w.mobs if m.alive and m.on is self]

    def tick(self, dt):
        now = self.clock.now
        if self.hp <= 0:
            self.dead_until = self.dead_until or now + 10
            self.foe = self.goal = None
            for m in self.attackers():
                m.on, m.pos = None, m.home
            if now >= self.dead_until:
                self.hp, self.dead_until, self.x, self.z = self.max_hp, 0.0, 0.0, 0.0
            return
        self.walk(dt, now)
        for m in self.attackers():
            m.pos = (self.x + 1, self.z)
            self.hp = max(0, self.hp - m.dmg * dt)
        if self.hp > 0 and not self.attackers():
            self.hp = min(self.max_hp, self.hp + self.regen * dt)
        self.fight(now)
        if self.casting and now >= self.casting[0]:
            (_, index, mounted), self.casting = self.casting, None
            if self.stone_ok and not self.attackers() and not mounted:
                _, self.x, self.z = self.w.waypoints[index]
                self.take(33916)
        if self.gathering:
            at, key, p, mounted = self.gathering
            if math.dist(p, (self.x, self.z)) > 1 or mounted:
                self.gathering = None
            elif now >= at:
                self.gathering = None
                if self.gathers:
                    self.give(self.w.herbs[key][3] if len(self.w.herbs[key]) > 3 else 5367)

    def walk(self, dt, now):
        goal = self.job or (None if self.busy else self.goal)
        if not goal or self.stuck:
            return
        d = math.dist(goal, (self.x, self.z))
        if self.detour > 0:  # a way round first: it moves and comes no nearer
            self.detour -= SPEED * dt
            self.x += SPEED * dt * (1 if int(self.detour / 100) % 2 else -1)
            self.moved_at = now
            return
        k = min(1, SPEED * dt / d) if d else 1
        if self.back > 0:  # the Daemon's ladder: walks off and comes back
            self.back -= SPEED * dt
            self.x, self.z = self.x - (goal[0] - self.x) * k, self.z - (goal[1] - self.z) * k
            self.moved_at = now
            return
        if self.fence and math.dist(self.fence[:2], (self.x + (goal[0] - self.x) * k, self.z + (goal[1] - self.z) * k)) < self.fence[2]:
            self.pressed += dt
            if self.job and self.pressed > 4:
                self.pressed, self.back = 0.0, 15.0
            return
        if d > 0.01:
            self.moved_at = now
        self.x, self.z = self.x + (goal[0] - self.x) * k, self.z + (goal[1] - self.z) * k
        if k == 1:
            self.goal = None
            if self.job:
                self.job = None
                self.last_job["state"] = "done"

    def wants(self):
        """Kinds the Daemon goes after by itself."""
        if self.auto:
            return {t for r, a in self.active.items() for s in [self.w.quests[r]["steps"][a["at"]]] for t, n in s["kill"].items() if a["killed"].get(t, 0) < n}
        return self.farm or set()

    def fight(self, now):
        if self.job or not self.busy:
            self.foe = None
            return
        if self.foe and self.foe.alive and now >= self.kill_at:
            m, self.foe = self.foe, None
            m.alive, m.on, m.back = False, None, now + m.respawn
            for c in self.w.chars:  # one party
                for r, a in c.active.items():
                    if c.near(m.home, 100) and m.tid in self.w.quests[r]["steps"][a["at"]]["kill"]:
                        a["killed"][m.tid] = a["killed"].get(m.tid, 0) + 1
        if not self.foe or not self.foe.alive:  # the next one at once
            pull = [m for m in self.w.mobs if m.alive and m.on is None and m.tid in self.wants() and self.near(m.pos, 45)]
            self.foe = next(iter(self.attackers()), None) or min(pull, key=lambda m: math.dist(m.pos, (self.x, self.z)), default=None)
            self.kill_at = now + KILL_S
            if self.foe:
                self.foe.on = self
