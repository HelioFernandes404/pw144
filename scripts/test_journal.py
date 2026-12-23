import json, tempfile, unittest
from journal import Journal, read


class T(unittest.TestCase):
    def test_time_goes_to_the_innermost_phase(self):
        t = [100.0]
        with tempfile.TemporaryDirectory() as d:
            j = Journal(d, clock=lambda: t[0])
            wait = j.phase("wait")(lambda: t.__setitem__(0, t[0] + 5))

            @j.phase("npc")
            def npc():
                t[0] += 2
                wait()
                t[0] += 1
            t[0] += 50  # between quests: not this quest's
            j.begin(7, "x", 1, 0)
            npc()
            t[0] += 4
            j.note("stuck", at="1,2")
            q = j.end("done", 2, 10, 60)
            self.assertEqual(q["spent"], {"npc": 3, "wait": 5, "other": 4})
            self.assertEqual((q["seconds"], q["exp"], len(q["events"])), (12, 60, 1))
            self.assertEqual(read(d)[0]["quest"], 7)

    def test_a_failure_still_closes_the_phase(self):
        t = [0.0]
        with tempfile.TemporaryDirectory() as d:
            j = Journal(d, clock=lambda: t[0])

            @j.phase("travel")
            def bad():
                t[0] += 3
                raise ValueError
            j.begin(1, "x", 1, 0)
            self.assertRaises(ValueError, bad)
            t[0] += 1
            self.assertEqual(j.end("later")["spent"], {"travel": 3, "other": 1})
            self.assertIsNone(j.end("done"))


unittest.main()
