"""scripts/front in a throwaway repository: `python3 -B scripts/test_front.py`."""
import os
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
for k in [k for k in os.environ if k.startswith("GIT_")]:
    del os.environ[k]  # set by the pre-commit hook: on 2026-12-23 these tests committed to the real repository through it


class Front(unittest.TestCase):
    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, self.tmp)
        self.main = self.tmp / "game"
        (self.main / "scripts").mkdir(parents=True)
        shutil.copy(HERE / "front", self.main / "scripts/front")
        self.gate("exit 0")
        self.git("init", "-q", "-b", "master")
        self.git("config", "user.email", "t@example.com")
        self.git("config", "user.name", "t")
        self.git("config", "core.hooksPath", "/dev/null")
        self.commit(self.main, "one")

    def gate(self, body):
        f = self.main / "scripts/check"
        f.write_text(f"#!/bin/bash\n{body}\n")
        f.chmod(0o755)

    def git(self, *w, at=None):
        return subprocess.run(["git", *w], cwd=at or self.main, capture_output=True, text=True, check=True).stdout.strip()

    def commit(self, at, name):
        (at / name).write_text(name)
        self.git("add", "-A", at=at)
        self.git("commit", "-qm", name, at=at)

    def front(self, *w, fails=False, at=None):
        r = subprocess.run([(at or self.main) / "scripts/front", *w], capture_output=True, text=True, check=False)
        self.assertEqual(r.returncode != 0, fails, r.stdout + r.stderr)
        return r.stdout + r.stderr

    def open(self, topic, *w, **k):
        return self.front("open", topic, "--no-build", *w, **k)

    def test_letters_topics_and_accounts(self):
        self.open("Mineração Rotas", "--account", "2")
        self.assertEqual(self.git("branch", "--show-current", at=self.tmp / "game-a"), "a/mineracao-rotas")
        self.assertIn("belongs to front A", self.open("wb", "--account", "2", fails=True))
        self.open("wb", "--account", "1", "3")
        self.assertIn("user's ok", self.open("more", fails=True))
        self.assertIn("B  wb", self.front("list"))

    def test_close_merges_and_frees_the_letter(self):
        self.open("one")
        a = self.tmp / "game-a"
        (a / "x").write_text("x")
        self.assertIn("commit first", self.front("close", at=a, fails=True))
        self.commit(a, "x")
        self.front("close", at=a)
        self.assertTrue((self.main / "x").exists())
        self.assertNotIn("a/one", self.git("branch"))
        self.open("two")
        self.assertEqual(self.git("branch", "--show-current", at=a), "a/two")

    def test_close_needs_the_check_and_the_current_master(self):
        self.gate("exit 1")
        self.commit(self.main, "gate")
        self.open("one")
        a = self.tmp / "game-a"
        self.commit(a, "x")
        self.assertIn("stays open", self.front("close", "a", fails=True))
        self.commit(self.main, "y")
        self.assertIn("sync first", self.front("close", "a", fails=True))
        self.front("sync", "a")
        self.assertTrue((a / "y").exists())
        self.assertFalse((self.main / "x").exists())

    def test_a_folder_with_work_is_not_reused(self):
        self.open("one")
        self.commit(self.tmp / "game-a", "x")
        (self.main / ".git/fronts.json").unlink()
        self.assertIn("not in master", self.open("two", fails=True))

    def test_a_hook_environment_does_not_redirect_it(self):
        other = self.tmp / "other"
        other.mkdir()
        self.git("init", "-q", at=other)
        env = {**os.environ, "GIT_DIR": str(other / ".git"), "GIT_INDEX_FILE": str(other / ".git/index")}
        r = subprocess.run([self.main / "scripts/front", "open", "one", "--no-build"], env=env, capture_output=True, text=True, check=False)
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertTrue((self.main / ".git/fronts.json").exists())
        self.assertFalse((other / ".git/fronts.json").exists())

    def test_an_existing_worktree_is_taken_in_as_it_is(self):
        self.git("worktree", "add", "-q", "-b", "old", str(self.tmp / "game-d"))
        self.open("old work", "--folder", str(self.tmp / "game-d"))
        self.assertEqual(self.git("branch", "--show-current", at=self.tmp / "game-d"), "old")
        self.assertIn("master's own", self.open("bad", "--folder", str(self.main), fails=True))


if __name__ == "__main__":
    unittest.main()
