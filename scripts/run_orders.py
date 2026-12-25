"""Orders to a quest runner while it plays (`tcg run ...`, docs/protocol/runner.md): pause, resume, skip, later, next, status, why.
The runner owns one `Orders`. A thread answers on runs/account-N/quest-run.sock and only writes the wish down; the
runner's own thread carries it out at its next look, so an order never cuts a move, a sale or a talk in half."""
import json, os, socket, time

LATER_S = 1800  # how long a quest put off stays out


class Orders:
    def __init__(self, run, account, partner, journal, clock=time.time):
        self.file, self.sock, self.log_file = run / "quest-run.pause", run / "quest-run.sock", run / "quest-run.log"
        self.account, self.partner, self.journal, self.clock = int(account), int(partner), journal, clock
        self.tries = {}  # Task -> times left; 2: not again in this run
        self.off = {}  # Task -> until when it is put off
        self.asked = []  # asked for with `next`: part of the queue, in front
        self.first = []  # of those, the ones still to be begun before anything else
        self.leave = None  # (Task under way, "skip" or "later")
        self.explain = lambda task: {}  # what the Daemon says about a Task
        self.held = lambda: []  # where the runner's own thread is
        self.redo = lambda task: None

    # ---- the runner's side
    def paused(self):
        return self.file.exists()

    def out(self):
        """Tasks not to be taken now: given up, or put off."""
        now = self.clock()
        return {t for t, n in list(self.tries.items()) if n >= 2} | {t for t, until in list(self.off.items()) if until > now}

    def waiting(self):
        """Something put off comes back later: the run is not over."""
        now = self.clock()
        return any(until > now for until in list(self.off.values()))

    def wanted(self, quest):
        """How the quest under way is to be left: "skip", "later" or ""."""
        order = self.leave
        return order[1] if order and quest and order[0] == quest else ""

    def ended(self, task):
        """Handed in or left (not a death): the order about it is carried out."""
        self.leave = None
        if task in self.first:
            self.first.remove(task)

    # ---- the other side
    def status(self):
        phase, quest = self.journal.now()
        cur, now = self.journal.cur, self.clock()
        return {
            "type": "run.status", "account": self.account, "partner": self.partner, "paused": self.paused(),
            "quest": {"id": quest, "name": cur["name"].removeprefix("ffff"), "seconds": round(now - cur["t0"])} if quest and cur else None,
            "phase": phase, "next": list(self.first), "leaving": bool(self.leave),
            "skipped": sorted(t for t, n in list(self.tries.items()) if n >= 2),
            "later": {str(t): round(u - now) for t, u in list(self.off.items()) if u > now},
        }

    def why(self, task=None):
        out = {**self.status(), "type": "run.why"}
        if task:
            out["task"] = {"id": task, "skipped": self.tries.get(task, 0) >= 2, "later_s": max(0, round(self.off.get(task, 0) - self.clock())), **self.explain(task)}
        else:
            lines = self.log_file.read_text(errors="replace").splitlines() if self.log_file.exists() else []
            out.update(held_in=self.held(), log=lines[-12:])
        return out

    def handle(self, r):
        what, task = r.get("type"), r.get("task")
        if what == "hello":
            return {"type": "hello", "protocol": 1, "account": self.account}
        if task is not None and (type(task) is not int or task <= 0):
            return {"type": "error", "error": "task: a quest id"}
        if what == "run.status":
            return self.status()
        if what == "run.why":
            return self.why(task)
        if what == "run.pause":
            self.file.touch()
        elif what == "run.resume":
            self.file.unlink(missing_ok=True)
        elif what in ("run.skip", "run.later"):
            quest = self.journal.now()[1]
            task = task or quest
            if not task:
                return {"type": "error", "error": "no quest under way: say which one"}
            if what == "run.skip":
                self.tries[task] = 2
            else:
                self.off[task] = self.clock() + LATER_S
            if task in self.first:
                self.first.remove(task)
            if task == quest:
                self.leave = (task, what[4:])
        elif what == "run.next":
            if not task:
                return {"type": "error", "error": "say which quest"}
            why = self.explain(task)
            if why.get("finished"):
                return {"type": "error", "error": f"{task} is finished already"}
            self.tries.pop(task, None)
            self.off.pop(task, None)
            if self.leave and self.leave[0] == task:
                self.leave = None
            self.redo(task)
            self.asked[:] = [task, *(t for t in self.asked if t != task)]
            self.first[:] = [task, *(t for t in self.first if t != task)]
            return {**self.status(), "task": {"id": task, **why}}
        else:
            return {"type": "error", "error": f"unknown order {what}"}
        return self.status()

    def serve(self):
        """One client at a time, one line per order. The runner's lock is held: a socket file found is an old one."""
        self.sock.unlink(missing_ok=True)
        s = socket.socket(socket.AF_UNIX)
        old = os.umask(0o177)
        try:
            s.bind(str(self.sock))
        finally:
            os.umask(old)
        s.listen(4)
        while True:
            c, _ = s.accept()
            try:
                c.settimeout(5)
                with c, c.makefile("rw") as f:
                    for line in f:
                        try:
                            answer = self.handle(json.loads(line))
                        except Exception as e:  # an order must never stop the quests
                            answer = {"type": "error", "error": repr(e)[:200]}
                        f.write(json.dumps(answer, ensure_ascii=False) + "\n")
                        f.flush()
            except OSError:
                pass
