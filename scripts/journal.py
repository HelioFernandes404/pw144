"""Quest journal of a runner: where the time of each quest goes, as data (runs/account-N/journal.jsonl), and the
position every second (track-YYYYMMDD.jsonl). Read by scripts/panel, scripts/stuck-watch and `python3 scripts/journal.py`."""
import functools, json, sys, threading, time
from pathlib import Path

PHASES = ("travel", "wait", "hunt", "npc", "care", "other")  # care: lessons, shopping, points
NAMES = {"1": "heliowb", "3": "heliowbgod"}
PT = {"travel": "andando", "wait": "esperando o parceiro", "hunt": "caçando", "npc": "no NPC", "care": "skills e compras", "other": "outros"}


class Journal:
    def __init__(self, run, clock=time.time):
        self.file, self.run, self.clock = Path(run) / "journal.jsonl", Path(run), clock
        self.stack, self.since, self.cur, self.lock = ["other"], clock(), None, threading.RLock()
        self.idle = dict.fromkeys(PHASES, 0.0)  # between quests

    def _write(self, d):
        with self.file.open("a") as f:
            f.write(json.dumps(d, ensure_ascii=False) + "\n")

    def _settle(self):
        """Time since the last change belongs to the innermost phase."""
        now = self.clock()
        (self.cur["s"] if self.cur else self.idle)[self.stack[-1]] += now - self.since
        self.since = now

    def phase(self, name):
        """Decorator: the time inside the function counts for `name`, less what it spends inside another phase."""
        def deco(fn):
            @functools.wraps(fn)
            def inner(*a, **k):
                with self.lock:
                    self._settle()
                    self.stack.append(name)
                try:
                    return fn(*a, **k)
                finally:
                    with self.lock:
                        self._settle()
                        self.stack.pop()
            return inner
        return deco

    def begin(self, quest, name, level, exp):
        with self.lock:
            self._settle()
            self.cur = {"quest": quest, "name": name, "t0": self.clock(), "level": level, "exp": exp, "s": dict.fromkeys(PHASES, 0.0), "events": []}

    def note(self, kind, **what):
        """Something worth counting: stuck, refused, stone, died, party."""
        with self.lock:
            e = {"kind": kind, "t": round(self.clock(), 1), **what}
            if self.cur:
                self.cur["events"].append(e)
            self._write({"type": "event", "quest": self.cur and self.cur["quest"], **e})

    def end(self, result, level=None, exp=None, gained=None, why=""):
        with self.lock:
            if not self.cur:
                return None
            self._settle()
            c, self.cur = self.cur, None
            now = self.clock()
            d = {"type": "quest", "quest": c["quest"], "name": c["name"], "result": result, "why": why, "t0": round(c["t0"], 1), "t": round(now, 1),
                 "seconds": round(now - c["t0"]), "spent": {k: round(v) for k, v in c["s"].items() if v >= 0.5}, "level": [c["level"], level],
                 "exp": gained, "events": c["events"]}
            self._write(d)
            return d

    def now(self):
        with self.lock:
            return self.stack[-1], self.cur and self.cur["quest"]

    def track(self, where):
        """`where()` -> (x, y, z, env) or None, from its own connection; one line a second, only when it changed."""
        def loop():
            last = None
            while True:
                try:
                    p = where()
                    if p and p != last:
                        phase, quest = self.now()
                        with (self.run / time.strftime("track-%Y%m%d.jsonl")).open("a") as f:
                            f.write(json.dumps([round(time.time(), 1), *[round(v, 1) for v in p], phase, quest]) + "\n")
                        last = p
                except Exception:  # the track must never stop the quests
                    time.sleep(5)
                time.sleep(1)
        threading.Thread(target=loop, daemon=True).start()


def read(run, n=30):
    f = Path(run) / "journal.jsonl"
    out = []
    for line in f.read_text(errors="replace").splitlines()[-400:] if f.exists() else []:
        try:
            d = json.loads(line)
        except ValueError:
            continue
        if d.get("type") == "quest":
            out.append(d)
    return out[-n:]


def main():
    root = Path(__file__).resolve().parent.parent
    for n in sys.argv[1:] or ["1", "3"]:
        for d in read(root / f"runs/account-{n}"):
            m = d["seconds"] / 60
            spent = ", ".join(f"{PT[k]} {v / 60:.1f}" for k, v in sorted(d["spent"].items(), key=lambda x: -x[1]))
            pace = f"{d['exp'] / m:.0f} exp/min" if d.get("exp") and m else "sem exp"
            print(f"{NAMES.get(n, n)}  {d['name'].removeprefix('ffff')}  {d['result']}  {m:.1f} min  {pace}  [{spent}]  {len(d['events'])} ocorrências")


if __name__ == "__main__":
    main()
