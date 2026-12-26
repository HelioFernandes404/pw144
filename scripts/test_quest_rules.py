"""The user's rules for scripts/quest-run, alone and together, in the offline world of quest_sim.py: `python3 -B scripts/test_quest_rules.py`.
Mark a bug found and not fixed yet with `expectedFailure`. `Mutants` breaks a rule in the source
and checks that its test notices."""
import fcntl
import json
import math
import socket
import struct
import sys
import threading
import time
import unittest

sys.dont_write_bytecode = True
import quest_sim as sim  # noqa: E402
from quest_sim import Char, World, step  # noqa: E402

WOLF, BEAR, GIVER, TAKER, STONE = 500, 501, 10, 11, 33916


class Case(unittest.TestCase):
    def setUp(self):
        self.w = World()
        self.addCleanup(self.w.close)
        self.w.npc(GIVER, 100, 0)
        self.w.npc(TAKER, 200, 0)

    def char(self, account=1, partner=0, args=(), pos=(0.0, 0.0), **has):
        c = Char(self.w, account, partner, args, pos)
        for k, v in has.items():
            setattr(c, k, v)
        return c

    def two(self, *args, **has):
        """Both runners, a little apart, started on the same quests."""
        a, b = self.char(1, 3, args, **has), self.char(3, 1, args, pos=(20.0, 20.0), **has)
        for c in (a, b):
            c.finished = [19000]  # the box quest
        return a, b

    def mains(self, *chars, until, limit=3600):
        self.w.clock.run(*[(c, c.q.main) for c in chars], until=until, limit=limit)
        self.assertEqual(self.w.clock.over, "until", "\n".join(f"--- {c.account}\n" + "\n".join(c.lines[-15:]) for c in chars))

    def took(self, fn):
        t = self.w.clock.now
        fn()
        return self.w.clock.now - t

    def waits(self, c):
        """Seconds of every wait for the partner that was logged."""
        return [int(x.split("after ")[1].split()[0]) for x in c.said("wait over")]

    def attack(self, c, n=1, tid=WOLF, **kw):
        out = self.w.pack_of(tid, n, c.x + 2, c.z, **kw)
        for m in out:
            m.on = c
        return out


class Lessons(Case):
    def lesson(self, ends, near=4):
        """The Daemon's lesson of skill 104 with trainer 10; `ends`: the state its job is in from the start."""
        c, have = self.char(pos=(100.0 - near, 0.0)), {104: 2}
        q = c.q
        q.lessons = lambda: [104] if have[104] < 3 else []
        q.skill_levels = lambda: dict(have)
        q.cli = lambda *w: {"what": {"trainer": {"npc": GIVER, "distance_m": 270}}} if "--dry-run" in w else {"job": {}}
        ask = c.ask
        q.D.ask = lambda what, *x, **kw: {"job": {"state": ends}} if what == "job.status" else ask(what, *x, **kw)
        q.at_npc = lambda npc, done, verb, i: have.update({i: have[i] + 1})
        return c, have

    def test_a_trip_that_fails_beside_the_trainer_still_learns_at_once(self):
        c, have = self.lesson("failed")
        self.assertLess(self.took(c.q.study_by_daemon), 15)
        self.assertEqual(have[104], 3)

    def test_a_trip_that_fails_far_away_is_given_up_at_once(self):
        c, have = self.lesson("failed", near=90)
        self.assertLess(self.took(c.q.study_by_daemon), 15)
        self.assertEqual(have[104], 2)
        self.assertTrue(c.said("LESSON failed"))


class Land(Case):
    def test_on_top_of_an_npc_it_has_landed(self):
        c = self.char(pos=(100.0, 0.0))
        c.y, c.env = c.ground + 280, 2
        c.do_land = lambda *w: c.__dict__.update(y=c.ground + 2.3, env=0)  # helioep at 470,568, 2026-12-23
        self.assertLess(self.took(c.q.land), 5)


class Pvp(Case):
    def mode(self, level, args=("--pvp",), answers=True):
        c, flag = self.char(args=args), [0]
        q = c.q
        q.state = lambda: {"character": {"level": level}}
        q.raw_state = lambda: {"pointers": {"host": 0}}
        q.read = lambda at, n: bytes([flag[0]])
        sent = []
        q.payload = lambda *v: (sent.append(v), flag.__setitem__(0, int(answers)))
        q.pvp()
        q.pvp()
        return sent

    def test_goes_on_at_30_and_is_asked_once(self):
        self.assertEqual(self.mode(30), [("pvp", 1)])

    def test_not_before_30_nor_without_the_option(self):
        self.assertEqual(self.mode(29), [])
        self.assertEqual(self.mode(30, args=()), [])

    def test_a_server_that_does_not_answer_is_not_asked_all_the_time(self):
        self.assertEqual(len(self.mode(30, answers=False)), 1)


class SellOld(Case):
    def shop(self, pays=True, away=0, args=("--sell-old",), price=30):
        c, bag, gold, asked = self.char(args=args), [(12839, 4, 1, 90), (2258, 7, 1, price)], [100], []
        q = c.q
        q.buyers, q.old_items, q.off = lambda: {GIVER}, lambda: list(bag), lambda *x: 0
        q.SPAWNS[GIVER] = [(c.x + away, c.z)]
        q.raw_state, q.u32 = lambda: {"pointers": {"host": 0}}, lambda at: gold[0]
        q.state = lambda: {"position": [c.x, 0, c.z]}
        q.close_window = lambda: None

        def at_npc(npc, done, *verb, tries=4, gate=None):
            gate()
            asked.append(verb)
            gold[0] += bag.pop(0)[3] if pays else bag.pop(0)[3] * 0
        q.at_npc = at_npc
        q.sell_old()
        return asked, bag

    def test_sells_all_one_by_one(self):
        self.assertEqual(self.shop(), ([("npcsell", 12839, 4, 1, 90), ("npcsell", 2258, 7, 1, 30)], []))

    def test_gear_worth_nothing_goes_too(self):
        self.assertEqual(self.shop(price=0)[1], [])

    def test_no_gold_for_the_first_keeps_the_rest(self):
        asked, bag = self.shop(pays=False)
        self.assertEqual((len(asked), len(bag)), (1, 1))

    def test_one_refused_does_not_keep_the_rest(self):
        """24387 was refused, and the six items behind it stayed in a full bag (heliowb, 2026-12-25)."""
        c = self.char(args=("--sell-old",))
        q, bag, gold = c.q, [(24387, 1, 1, 0), (8039, 2, 30, 5), (36092, 3, 20, 5)], [100]
        q.buyers, q.off = lambda: {GIVER}, lambda *x: 0
        q.old_items = lambda: [i for i in bag if i[0] not in q.REFUSED]
        q.SPAWNS[GIVER] = [(c.x, c.z)]
        q.raw_state, q.u32 = lambda: {"pointers": {"host": 0}}, lambda at: gold[0]
        q.state = lambda: {"position": [c.x, 0, c.z]}
        q.close_window = lambda: None

        def at_npc(npc, done, verb, tid, *rest, tries=4, gate=None):
            if tid == 24387:
                raise q.Skip("not confirmed")
            bag[:] = [i for i in bag if i[0] != tid]
            gold[0] += 150
        q.at_npc = at_npc
        q.sell_old()
        self.assertEqual([i[0] for i in bag], [24387])

    def test_not_far_away_nor_without_the_option(self):
        self.assertEqual(self.shop(away=500)[0], [])
        self.assertEqual(self.shop(args=())[0], [])


class ClearFoes(Case):
    def test_kills_the_attacker_and_leaves_its_quiet_kin(self):
        c = self.char()
        foe, quiet = self.attack(c), self.w.pack_of(WOLF, 3, 10, 10)
        self.assertTrue(c.q.clear_foes())
        self.assertFalse(foe[0].alive)
        self.assertTrue(all(m.alive and m.on is None for m in quiet))
        self.assertTrue(all(o.get("here") and WOLF not in o["monsters"] and o["monsters"] for o in c.orders("farm.start")))
        self.assertIsNone(c.farm)

    def test_a_second_attacker_of_another_kind_is_fought_too(self):
        c = self.char()
        foes = self.attack(c) + self.attack(c, tid=BEAR)
        c.q.clear_foes()
        self.assertFalse(any(m.alive for m in foes))

    def test_a_boss_that_follows_is_not_fought(self):
        c = self.char()
        c.q.cli = lambda *w, **kw: {"monsters": [{"monster": BEAR, "full_hp": 2149922}, {"monster": WOLF, "full_hp": 18333}]}
        big = self.attack(c, tid=BEAR)
        self.assertFalse(c.q.clear_foes())
        self.assertEqual(c.orders("farm.start"), [])
        self.assertTrue(big[0].alive)
        self.setUp()
        c = self.char()
        c.q.cli = lambda *w, **kw: {"monsters": [{"monster": WOLF, "full_hp": 18333}]}
        self.attack(c)
        self.assertTrue(c.q.clear_foes())  # the usual ones still are

    def test_gives_up_after_its_time(self):
        c = self.char()
        self.attack(c, respawn=0.1)
        c.fight = lambda now: None  # out of its reach
        self.assertTrue(40 < self.took(c.q.clear_foes) < 50)
        self.assertIsNone(c.farm)
        self.assertTrue(20 < self.took(lambda: c.q.clear_foes(20)) < 23)

    def test_nothing_to_do(self):
        c = self.char()
        self.assertFalse(c.q.clear_foes())
        self.attack(c)
        c.env = 2
        self.assertFalse(c.q.clear_foes())
        c.env, c.q.a.walk = 0, False
        self.assertFalse(c.q.clear_foes())
        self.assertEqual(c.orders("farm.start"), [])

    def test_death_in_it_does_not_leave_auto_farm_on(self):
        """With Auto Farm on the Daemon refuses every trip and drops every order. (Here the monsters show it as their target
        for one more second after its death.)"""
        self.w.quest(7, GIVER, step(8, 3, TAKER))
        c = self.char(args=(7,), lag=1.0, hp=30.0, finished=[19000])
        self.attack(c, dmg=8)
        self.mains(c, until=lambda: 7 in c.finished, limit=900)


class Stone(Case):
    def stones(self, **has):
        self.w.waypoints = [("Vila", 400, 0)]
        c = self.char(**has)
        c.give(STONE, 40)
        return c

    def test_only_when_it_saves_150_m(self):
        c = self.stones()
        self.assertFalse(c.q.stone((270, 0)))  # 270 -> 130: 140 saved
        self.assertEqual(c.verbs("stone"), [])
        self.assertTrue(c.q.stone((280, 0)))  # 280 -> 120: 160 saved
        self.assertEqual((c.x, c.bag(STONE)), (400, 39))

    def test_the_teleporter_near_by_saves_the_stone(self):
        c = self.stones()
        c.teleporter = (3000, 100)
        self.assertTrue(c.q.stone((500, 0)))
        self.assertEqual((c.x, c.bag(STONE), c.gold), (400, 40, 10**6 - 3000))

    def test_climbs_to_a_teleporter_on_a_deck(self):
        c = self.stones()
        c.teleporter, climbed = (3000, 100), []
        c.q.npcs = lambda ids: [(4117, 100.0, 0.0)]
        c.q.climb_to = climbed.append
        self.assertTrue(c.q.stone((500, 0)))
        self.assertEqual(climbed, [(4117, 100.0, 0.0)])

    def test_flies_to_a_teleporter_with_no_way_on_foot(self):
        c = self.stones()
        c.teleporter, flown, start = (3000, 100), [], c.on_job_start
        c.winged, c.q.WINGS[0] = True, 0.0

        def job(**kw):
            if kw.get("kind") == "teleport" and not kw.get("dry_run") and not flown:
                c.last_job = {"id": 0, "state": "failed", "reason": "blocked"}
                return {"job": dict(c.last_job)}
            got = start(**kw)
            for hop in got.get("what", {}).get("route", {}).get("hops", []):
                hop["npc"] = 29198
            return got
        c.on_job_start, c.q.cli = job, lambda *w: flown.append(w)
        self.assertTrue(c.q.stone((500, 0)))
        self.assertEqual((flown, c.x, c.bag(STONE)), ([("go", "npc", 29198, "--fly")], 400, 40))

    def test_a_dear_or_a_far_teleporter_is_for_when_the_stones_are_gone(self):
        for offer in ((23000, 100), (3000, 400)):
            c = self.stones()
            self.w.waypoints = [("Longe", 900, 0)]
            c.teleporter = offer
            self.assertTrue(c.q.stone((1000, 0)))
            self.assertEqual((c.bag(STONE), c.gold), (39, 10**6))
            c.x = 0.0
            c.take(STONE, 29)
            self.assertTrue(c.q.stone((1000, 0)))
            self.assertEqual((c.bag(STONE), c.gold), (10, 10**6 - offer[0]))

    def test_few_stones_are_kept_for_long_trips(self):
        c = self.stones()
        c.take(STONE, 15)
        self.assertFalse(c.q.stone((500, 0)))  # 400 saved
        self.w.waypoints = [("Longe", 900, 0)]
        self.assertTrue(c.q.stone((1000, 0)))

    def test_not_when_the_waypoint_is_no_closer(self):
        c = self.stones()
        self.assertFalse(c.q.stone((-600, 0)))
        self.assertFalse(c.q.stone((200, 0)))

    def test_ten_are_kept(self):
        c = self.stones()
        self.w.waypoints = [("Longe", 900, 0)]
        c.take(STONE, 30)
        self.assertFalse(c.q.stone((1000, 0)))
        c.give(STONE)
        self.assertTrue(c.q.stone((1000, 0)))
        self.assertEqual(c.bag(STONE), 10)
        self.w.waypoints, c.x = [("Perto", 1040, 0)], 1100.0
        self.assertTrue(c.q.stone((1000, 0), stuck=True))  # held on a roof or in a hole: that is what they are kept for
        self.assertEqual(c.bag(STONE), 9)

    def test_dismounts_first(self):
        c = self.stones(riding=True)
        self.assertTrue(c.q.stone((500, 0)))
        self.assertEqual(len(c.verbs("stone")), 1)

    def test_refused_in_combat_clears_the_foes_and_tries_again(self):
        c = self.stones()
        real, late = c.do_stone, []

        def ambush(*w):  # they come during the first cast
            if not late:
                late.extend(self.attack(c, 2))
            real(*w)
        c.do_stone = ambush
        self.assertTrue(c.q.stone((500, 0)))
        self.assertFalse(any(m.alive for m in late))
        self.assertEqual(len(c.verbs("stone")), 2)

    def test_four_failures_stop_its_use(self):
        c = self.stones(stone_ok=False)
        for _ in range(4):
            self.assertFalse(c.q.stone((500, 0)))
        n = len(c.verbs("stone"))
        self.assertFalse(c.q.stone((500, 0)))
        self.assertEqual((len(c.verbs("stone")), c.q.STONE_FAILS), (n, [4]))

    def test_easiest_counts_the_stone(self):
        c = self.stones()
        self.assertEqual(c.q.easiest([(-300, 0), (420, 0)]), (420, 0))
        c.take(STONE, 30)
        self.assertEqual(c.q.easiest([(-300, 0), (420, 0)]), (-300, 0))


class Wings(Case):
    """Trips compared in seconds, the climb to a plateau counted (user, 2026-12-23)."""

    def flyer(self, *waypoints, **has):
        self.w.waypoints = list(waypoints)
        c = Char(self.w, wings=True)
        for k, v in has.items():
            setattr(c, k, v)
        c.give(STONE, 20)
        return c

    def test_the_lp_sells_only_what_the_user_freed(self):
        self.assertEqual(set(self.flyer().q.OLD), {12602, 12600})

    def test_a_stone_when_it_saves_30_s(self):
        c = self.flyer(("Vila", 400, 0))
        self.assertFalse(c.q.stone((300, 0)))  # 80 s; by stone 12 + 40
        self.assertTrue(c.q.stone((400, 0)))  # 100 s; by stone 12
        self.assertEqual(c.bag(STONE), 19)

    def test_the_climb_counts(self):
        c = self.flyer(("Vale", 150, 0), ("Platô", 0, 200))
        c.q.GROUND.update({(150.0, 0.0): 200, (0.0, 200.0): 450, (150.0, 100.0): 450})
        self.assertTrue(c.q.stone((150.0, 100.0)))  # the valley is nearer, but 250 m below it
        self.assertEqual((c.x, c.z), (0, 200))

    def test_clears_its_foes_in_the_water_before_the_stone(self):
        c = self.flyer(("Vila", 2000, 0), env=1)
        foes = self.attack(c, 2)  # with them on it the stone was refused 8 times (helioep at 688,953, 2026-12-23)
        self.assertTrue(c.q.stone((2000, 0)))
        self.assertFalse(any(m.alive for m in foes))

    def test_takes_off_from_the_water_by_the_daemon(self):
        c = self.flyer(env=1)
        start = c.on_job_start
        c.on_job_start = lambda **kw: (c.__dict__.update(env=2), start(**kw))[1]
        self.assertTrue(c.q.ashore((500.0, 0.0)))
        self.assertFalse(c.busy)
        self.assertEqual(c.said("swimming to"), [])

    def test_walks_round_what_bars_the_straight_line(self):
        c = self.flyer()
        c.on_move_to = lambda x, z: {}  # a stone in the way: it does not move
        c.q.go = lambda p, near, *x, **kw: math.dist(p, (c.x, c.z)) <= near
        self.assertTrue(c.q.reach((60.0, 0.0), 3))
        self.assertTrue(c.said("on foot by the Daemon"))
        self.assertEqual(c.verbs("fly"), [])

    def planned(self, *found, waypoints=()):
        """A character whose map files answer with these ways, for every place."""
        c = self.flyer(*waypoints)
        c.q.SOLIDS, c.q.a.ride = c.q.ROOT, True  # exists
        c.cli["itinerary"] = {"goals": [[{"stone": -1, "cruise_y": 0, "path_m": 0, **w} for w in found]]}
        return c

    def test_the_itinerary_says_horse(self):
        c = self.planned({"by": "horse", "seconds": 60}, {"by": "wings", "seconds": 90, "cruise_y": 260})
        self.assertTrue(c.q.reach((400.0, 0.0), 3))
        self.assertTrue(c.said("on the horse"))
        self.assertEqual(c.verbs("fly"), [])

    def test_the_itinerary_says_horse_up_a_hill(self):
        """25 m higher was always flown to; there is a way by ground."""
        c = self.planned({"by": "horse", "seconds": 47}, {"by": "wings", "seconds": 59, "cruise_y": 300})
        c.q.GROUND[400.0, 0.0] = 240.0
        c.q.reach((400.0, 0.0), 3)
        self.assertTrue(c.said("on the horse"))

    def test_the_itinerary_says_wings_and_how_high(self):
        c = self.planned({"by": "wings", "seconds": 60, "cruise_y": 330}, {"by": "horse", "seconds": 90})
        c.q.BUILDINGS.crest = lambda a, b: 600  # an island in the sky, far over the free way
        high, up = [], []
        c.do_fly = lambda: setattr(c, "env", 2)
        c.do_hold = lambda k: up.append(int(k))

        def climb(dt):
            c.y += 5.5 * dt if c.env == 2 and up and up[-1] == 8 else 0
            high.append(c.y)

        self.w.clock.hooks.append(climb)
        c.q.land = lambda: (setattr(c, "env", 0), setattr(c, "y", 200.0))
        self.assertTrue(c.q.reach((400.0, 0.0), 3))
        self.assertEqual(c.said("trip by the Daemon") + c.said("buildings on the way"), [])
        self.assertGreater(max(high), 330)
        self.assertLess(max(high), 400)

    def test_the_itinerary_says_which_stone(self):
        c = self.planned({"by": "horse", "seconds": 40, "stone": 1}, {"by": "horse", "seconds": 90}, waypoints=(("Perto", 900, 0), ("Outra", 1500, 0)))
        self.assertTrue(c.q.stone((1000.0, 0.0)))
        self.assertTrue(c.said("stone to Outra"))
        c = self.planned({"by": "horse", "seconds": 40}, {"by": "horse", "seconds": 30, "stone": 0}, waypoints=(("Perto", 900, 0),))
        self.assertFalse(c.q.stone((1000.0, 0.0)))

    def test_without_the_map_files_the_older_rules_decide(self):
        c = self.flyer()
        c.q.SOLIDS = c.q.ROOT
        c.cli["itinerary"] = {"error": "no map"}
        self.assertEqual(c.q.itinerary((400.0, 0.0)), [])
        self.assertTrue(c.q.reach((400.0, 0.0), 3))

    def test_no_flight_to_where_it_stands(self):
        c = self.flyer()
        c.q.fly((3.0, 0.0))
        self.assertEqual(c.verbs("fly"), [])

    def test_an_island_in_the_sky_is_no_roof(self):
        c = self.planned()
        c.q.GROUND[0.0, 0.0] = 200
        c.q.BUILDINGS.top = lambda x, z: 600
        c.cli["probe"] = lambda *a: {"points": [{"levels": [[190, 200], [560, 600]], "hit_m": None}] * (len(a) - 1)}
        self.assertIsNone(c.q.beside((0.0, 0.0)))

    def test_a_stop_waits_for_the_end_of_the_fight(self):
        c, seen = self.flyer(), []
        c.q.clear_foes = lambda s: seen.append((c.q.STOP.exists(), c.q.state()["vitals"]["hp"] > 0))  # asks for the state itself
        c.q.STOP.touch()
        self.assertRaises(SystemExit, c.q.state)
        self.assertEqual(seen, [(True, True)])
        self.assertFalse(c.q.STOP.exists())

    def test_under_a_deck_it_flies_by_itself(self):
        c = self.flyer()
        c.q.a.ride = True
        c.q.BUILDINGS.top = lambda x, z: 1000.0
        self.assertFalse(c.q.ride((800.0, 0.0)))
        self.assertTrue(c.said("own flight"))
        self.assertEqual(c.said("trip by the Daemon"), [])

    def test_a_trip_that_paces_near_its_goal_ends(self):
        c = self.flyer()
        c.x, ask, start = 19.0, c.ask, c.clock.time()
        running = {"job": {"state": "running"}}
        c.ask = lambda verb, *x, **kw: running if verb in ("job.start", "job.status") else ask(verb, *x, **kw)
        c.q.a.ride = True
        self.assertFalse(c.q.ride((0.0, 0.0)))
        self.assertTrue(c.said("no closer than 19 m"))
        self.assertLess(c.clock.time() - start, 40)

    def test_sees_the_wall_before_walking_into_it(self):
        c = self.flyer()
        c.q.walls_between, walked = (lambda start, goals: [True] * len(goals)), []
        c.q.go = lambda p, near, *x, **kw: walked.append(c.said("on foot by the Daemon")) or math.dist(p, (c.x, c.z)) <= near
        self.assertTrue(c.q.reach((60.0, 0.0), 3))
        self.assertTrue(c.said("a wall on the straight way"))
        self.assertTrue(walked[0])  # no straight try before the way round

    def test_lands_on_the_side_that_sees_the_goal(self):
        c = self.flyer()
        c.q.GROUND[0.0, 0.0] = 200
        c.q.BUILDINGS.top = lambda x, z: 230 if math.hypot(x, z) < 8 else None
        first = c.q.beside((0.0, 0.0))
        c.q.walls_between = lambda start, goals: [g[0] > -5 for g in goals]  # the only door looks west
        self.assertGreater(first[0], 0)
        self.assertLess(c.q.beside((0.0, 0.0))[0], -5)
        c.q.walls_between = lambda start, goals: [True] * len(goals)
        self.assertEqual(c.q.beside((0.0, 0.0)), first)  # none sees it: as before

    def test_what_bars_the_line_is_told_from_the_counter_of_an_npc(self):
        c = self.flyer()
        c.q.SOLIDS = c.q.ROOT  # exists
        c.q.cli = lambda *args: {"points": [{"hit_m": None}, {"hit_m": 10.6}, {"hit_m": 48.5}, {"hit_m": None}]}
        goal = (50.0, 200.0, 0.0)
        self.assertEqual(c.q.walls_between((0.0, 200.0, 0.0), [goal] * 3), [True, False, False])
        c.q.cli = lambda *args: {"error": "no solids file"}
        self.assertEqual(c.q.walls_between((0.0, 200.0, 0.0), [goal]), [False])

    def test_hands_in_to_the_npc_beside_a_waypoint(self):
        c = self.flyer(("Vila", 2000, 0))
        c.q.SPAWNS[TAKER] = [(-600.0, 0.0), (2010.0, 0.0)]
        c.q.GROUND.update({(-600.0, 0.0): 200, (2010.0, 0.0): 200})
        self.w.npc(TAKER, 2010, 0)
        done = []
        c.do_taskreturn = lambda *w: done.append(c.x)
        c.q.at_npc(TAKER, lambda: bool(done), "taskreturn", 1, 0)
        self.assertGreater(done[0], 1900)


    def test_a_monster_never_selected_is_alive(self):
        c = self.flyer()
        at, f = 0x20000000, sim.SYM["structs"]["npc"]["fields"]
        put = lambda k, v: self.w.poke(at + f[k]["offset"], sim.struct.pack("<I", v))
        c.q.OBJECT[7] = at
        put("id", 7)
        self.assertGreater(c.q.air_foe(7)[1], 0)  # the server has not said its HP yet
        put("max_hp", 6130)
        self.assertEqual(c.q.air_foe(7)[1], 0)


class NoWay(Case):
    def test_to_and_fro_ends_the_trip_early(self):
        c = self.char(args=("--ride", "--walk"), stuck=True)
        x0 = c.x
        self.w.clock.hooks.append(lambda dt: setattr(c, "x", x0 + (12 if int(self.w.clock.now / 5) % 2 else 0)))
        self.assertLess(self.took(lambda: self.assertFalse(c.q.ride((600.0, 0.0), again=True))), 90)
        self.assertTrue(c.q.no_way((600.0, 0.0)))
        self.assertFalse(c.q.no_way((900.0, 0.0)))

    def test_the_partner_learns_of_it_and_takes_the_same_ground(self):
        a, b = self.two("7")
        pts = [(300.0, 0.0), (700.0, 0.0)]
        self.assertEqual(a.q.common_ground(8, pts), pts[0])
        b.x = 720.0
        self.assertEqual(b.q.common_ground(8, pts), pts[0])
        a.q.lose(pts[0])
        self.assertTrue(b.q.no_way(pts[0]))
        self.assertEqual(b.q.common_ground(8, pts[1:]), pts[1])

    def test_the_second_account_waits_for_the_choice_of_the_first(self):
        a, b = self.two("7")
        pts, told = [(300.0, 0.0), (700.0, 0.0)], []
        b.x, t0 = 720.0, self.w.clock.now
        first, second = (a, b) if int(a.q.a.account) < int(b.q.a.account) else (b, a)
        first.x, second.x = 290.0, 720.0

        def choose(dt):
            if self.w.clock.now > t0 + 2 and not told:
                told.append(1)
                first.q.pair_put(ground=[8, list(pts[0]), first.q.time.time()])
        self.w.clock.hooks.append(choose)
        self.assertEqual(second.q.common_ground(8, pts), pts[0])

    def test_a_bad_line_in_the_file_is_passed_over(self):
        c = self.char()
        f = c.q.ROOT / "runs/shared/no-way.txt"
        f.parent.mkdir(parents=True, exist_ok=True)
        f.write_text("  \n # words\n540 613\nx y z\n430 550 3 # good\n")
        self.assertTrue(c.q.no_way((300.0, 0.0)))
        self.assertFalse(c.q.no_way((1400.0, 630.0)))

    def test_a_hunt_with_no_way_at_all_is_left(self):
        self.w.npc(WOLF, 300, 0)
        c = self.char()
        c.active[7] = {"at": 0, "killed": {}}
        self.w.quest(7, GIVER, step(9, 1, GIVER, kill={WOLF: 4}))
        c.q.no_way = lambda p: True
        self.assertRaises(c.q.Skip, c.q.hunt, 7, 9, self.w.clock.now + 900)

    def test_a_boss_is_no_target_and_no_neighbour(self):
        c = self.char(partner=0)
        c.q.STRONG = {BEAR}
        c.q.SPAWNS[BEAR] = [(300.0, 0.0)]
        self.assertTrue(c.q.no_way((370.0, 0.0)))
        self.assertFalse(c.q.no_way((390.0, 0.0)))
        c.active[7] = {"at": 0, "killed": {}}
        self.w.quest(7, GIVER, step(9, 1, GIVER, kill={BEAR: 1}))
        with self.assertRaisesRegex(c.q.Skip, "the target is a boss"):
            c.q.hunt(7, 9, self.w.clock.now + 900)

    def test_a_boss_that_joins_the_hunt_is_fled_from_by_air(self):
        for worn in (True, False):
            self.setUp()
            c = self.char(pos=(0.0, 0.0))
            c.winged, c.q.STRONG = worn, {BEAR}
            asked = len(c.asked)
            self.attack(c, tid=BEAR)
            c.fight = lambda now: None
            self.took(lambda: c.q.flee((600.0, 0.0)))
            self.assertEqual(bool([1 for _, what, kw in c.asked[asked:] if what == "job.start" and kw.get("fly")]), worn)

    def test_a_late_to_and_fro_is_still_noticed(self):
        c = self.char(args=("--ride", "--walk"), detour=1500.0)
        x0 = []

        def held(dt):
            if c.detour <= 0:
                x0 or x0.append(c.x)
                c.stuck, c.x = True, x0[0] + (12 if int(self.w.clock.now / 5) % 2 else 0)
        self.w.clock.hooks.append(held)
        self.assertFalse(c.q.ride((3000.0, 0.0), again=True))
        self.assertTrue(c.said("to and fro"))


class Stall(Case):
    def idle(self, c, seconds=200, quest=7):
        """Stands in a quest calling `state`; the seconds until it was thrown out, or None."""
        t0 = self.w.clock.now

        def stand():
            c.q.J.begin(quest, "x", 1, 0)
            try:
                c.q.wait(lambda s: False, seconds)
            except c.q.Skip:
                return self.w.clock.now - t0
        return c.watched(stand)

    def test_fires_after_90_s_of_nothing(self):
        self.assertTrue(90 <= self.idle(self.char()) <= 100)

    def test_progress_holds_it_off(self):
        for what in ("exp", "hp", "x"):
            c = self.char(regen=0.0)

            def go_on(dt, c=c, what=what):
                if int(self.w.clock.now) % 40 == 0:
                    setattr(c, what, getattr(c, what) + (3 if what == "x" else -1 if what == "hp" else 1))
            self.w.clock.hooks.append(go_on)
            self.assertIsNone(self.idle(c), what)

    def test_to_and_fro_on_a_trip_is_a_stall(self):
        """12 m there and back at the Portão Sul (2026-12-23)."""
        c = self.char(stuck=True)
        c.job = (600.0, 0.0)
        x0 = c.x
        self.w.clock.hooks.append(lambda dt: setattr(c, "x", x0 + (12 if int(self.w.clock.now / 5) % 2 else 0)))
        self.assertTrue(90 <= (self.idle(c) or 0) <= 100)

    def test_not_while_it_stands_on_purpose(self):
        c = self.char()
        c.challenge = True
        c.q.state = c.q.raw_state
        self.assertIsNone(self.idle(c))
        c = self.char()
        c.q.HOLD[0] = self.w.clock.now + 150
        self.assertIsNone(self.idle(c))
        c = self.char()
        c.fight = lambda now: None
        c.farm, c.foe = set(), sim.Mob(1, WOLF, 0, 0)
        self.assertIsNone(self.idle(c))
        c = self.char()
        self.assertIsNone(self.idle(c, quest=0))

    def test_not_while_dead(self):
        c = self.char(hp=0.0)
        c.dead_until = self.w.clock.now + 1e6
        c.q.state = c.q.raw_state
        self.assertIsNone(self.idle(c))

    def test_not_while_waiting_for_the_partner(self):
        c = self.char(partner=3)
        self.w.keep_pair(3, quest=7, rank=0)
        c.q.J.begin(7, "x", 1, 0)
        c.watched(lambda: c.q.abreast(7, 1, 0, "x"))
        self.assertTrue(self.waits(c)[0] >= 900)

    def test_later_then_skipped(self):
        """Walled in with a quest far away: left twice, then the next quest is played."""
        self.w.quest(7, GIVER, step(8, 3, TAKER))
        c = self.char(args=(7,), stuck=True, finished=[19000])
        self.mains(c, until=lambda: c.said("SKIPPED 7"), limit=900)
        self.assertEqual((len(c.said("LATER 7")), len(c.said("SKIPPED 7"))), (1, 1))
        self.assertTrue(any("nothing happened" in x for x in c.said("LATER 7") + c.said("SKIPPED 7")))

    def test_leaving_a_quest_ends_the_trip_under_way(self):
        """A job left running holds every other order of the runner."""
        self.w.quest(7, GIVER, step(8, 3, TAKER))
        c = self.char(args=(7,), stuck=True, finished=[19000])
        self.mains(c, until=lambda: c.said("LATER 7"), limit=900)
        self.w.clock.sleep(1)
        self.assertIsNone(c.job)

    def test_a_long_way_round_is_not_cut_while_it_advances(self):
        c = self.char(args=("--ride",), detour=2000.0)
        self.assertTrue(c.q.ride((300.0, 0.0)))
        self.assertEqual(len(c.orders("job.start")), 1)

    def test_death_on_a_trip_ends_it(self):
        self.w.quest(7, GIVER, step(8, 3, TAKER))
        c = self.char(args=(7,), finished=[19000])
        self.w.clock.hooks.append(lambda dt: c.x > 60 and not c.said("DIED") and setattr(c, "hp", 0))
        self.mains(c, until=lambda: 7 in c.finished, limit=900)
        self.assertEqual(c.said("trip refused"), [])

    def test_death_on_the_way_to_a_lesson_ends_that_trip(self):
        self.w.quest(7, GIVER, step(8, 3, TAKER))
        c, went = self.char(args=(7,), finished=[19000]), []

        def study():  # the Daemon's trip to the trainer, and a death on it
            if not went:
                went.append(1)
                c.q.D.ask("job.start", "job", kind="goto", x=900.0, z=0.0)
                c.q.nap(3, 0.5)
                c.hp = 0
                c.q.state()

        c.q.study = study
        stops = lambda: len(c.orders("job.stop"))
        n = stops()
        self.mains(c, until=lambda: 7 in c.finished, limit=900)
        self.assertGreater(stops(), n)
        self.assertEqual(c.said("trip refused"), [])

    def test_two_gathers_at_one_place_are_not_a_stall(self):
        """Each wait is 45 s: together they are the 90 s of the watch."""
        self.w.npc(6768, 30, 0)
        self.w.herbs = [(6768, 30, 0), (6768, 32, 0), (6768, 34, 0)]
        self.w.quest(7, GIVER, step(1935, 2, TAKER, item=(5367, 1)))
        c = self.char(gathers=False)
        c.active[7] = {"at": 0, "killed": {}}
        self.w.clock.hooks.append(lambda dt: setattr(c, "gathers", len(c.verbs("gather")) >= 3))
        c.q.J.begin(7, "x", 1, 0)
        c.watched(lambda: c.q.collect(7, 1935, self.w.clock.now + 3600))
        self.assertEqual(c.bag(5367), 1)


class Npc(Case):
    def test_a_refused_quest_is_asked_twice_and_never_again(self):
        self.w.quest(7, GIVER, step(8, 3, TAKER))
        self.w.quest(6, GIVER, step(9, 3, TAKER))
        c = self.char(args=(7, 6), refuses={7}, finished=[19000])
        self.mains(c, until=lambda: 6 in c.finished, limit=900)
        self.w.clock.sleep(1)
        self.assertEqual(len(c.said("taskaccept not confirmed")), 2)
        self.assertEqual((len(c.said("SKIPPED 7")), c.said("LATER 7")), (1, []))

    def test_refused_is_raised(self):
        self.w.quest(7, GIVER, step(8, 3, TAKER))
        c = self.char(refuses={7})
        self.assertRaises(c.q.Refused, c.play, 7)

    def behind_a_counter(self, r_, walk_m=100):
        """Hands in to an NPC that nothing gets nearer to than `r_`."""
        self.w.quest(7, GIVER, step(8, 3, TAKER))
        c = self.char(pos=(200.0 - walk_m, 0.0), fence=(200, 0, r_))
        c.active[7] = {"at": 0, "killed": {}}
        return c, self.took(lambda: c.q.at_npc(TAKER, lambda: 7 not in c.active, "taskreturn", 8, 0))

    def test_talks_from_the_first_place_it_touches(self):
        """444,564: it walked round and back for 100 s, then the NPC answered from where it had stood first."""
        c, took = self.behind_a_counter(5.2)
        self.assertLess(took, 100 / sim.SPEED + 12)
        self.assertEqual((c.said("no way around"), c.said("not confirmed")), ([], []))

    def test_goes_round_when_it_is_too_far_to_talk(self):
        with self.assertRaisesRegex(Exception, "not confirmed by NPC"):
            self.behind_a_counter(6.2)
        self.assertTrue(self.w.chars[-1].said("no way around"))

    def test_goes_round_when_the_first_place_is_refused(self):
        self.w.quest(7, GIVER, step(8, 3, TAKER))
        c = self.char(pos=(150.0, 0.0), fence=(200, 0, 5.2), refuses={8})
        c.active[7] = {"at": 0, "killed": {}}
        self.assertRaises(c.q.Skip, c.q.at_npc, TAKER, lambda: 7 not in c.active, "taskreturn", 8, 0)
        self.assertTrue(c.said("no way around"))

    def test_a_hand_in_has_four_attempts(self):
        """And the stall watch does not cut them short."""
        self.w.quest(7, GIVER, step(8, 3, TAKER))
        c = self.char(refuses={8})
        c.active[7] = {"at": 0, "killed": {}}
        with self.assertRaises(c.q.Skip) as e:
            c.watched(lambda: c.play(7))
        self.assertNotIsInstance(e.exception, c.q.Refused)
        self.assertEqual(len(c.said("taskreturn not confirmed")), 4)

    def test_the_partner_is_waited_for_even_when_the_npc_loads_late(self):
        """The gate runs in the first attempt only, and that one ends early when the NPC is not loaded yet."""
        self.w.quest(7, GIVER, step(8, 3, TAKER))
        c, gated = self.char(pos=(200, 0)), []
        c.active[7] = {"at": 0, "killed": {}}
        self.w.loads[TAKER] = self.w.clock.now + 2
        c.q.at_npc(TAKER, lambda: 7 not in c.active, "taskreturn", 8, 0, gate=lambda: gated.append(1))
        self.assertEqual(gated, [1])


class Play(Case):
    def test_a_quest_from_end_to_end(self):
        self.w.quest(7, GIVER, step(8, 3, TAKER), step(9, 1, GIVER, kill={WOLF: 3}))
        self.w.npc(WOLF, 300, 0)
        self.w.pack_of(WOLF, 5, 300, 0)
        c = self.char()
        c.watched(lambda: c.play(7))
        self.assertEqual(c.finished, [7])

    def test_gone_without_being_finished(self):
        for again in (False, True):
            self.w.quest(7, GIVER, step(8, 3, TAKER), again=again)
            c = self.char()
            c.active[7] = {"at": 0, "killed": {}}
            self.w.clock.hooks.append(lambda dt, c=c: c.x > 100 and c.active.clear())  # given up by hand on the way
            if again:
                c.play(7)
            else:
                self.assertRaisesRegex(c.q.Skip, "without being finished", c.play, 7)

    def test_a_repeatable_quest_is_done_once_handed_in(self):
        self.w.quest(7, GIVER, step(8, 3, TAKER), again=True)
        c = self.char()
        c.play(7)
        self.assertEqual((c.active, c.finished), ({}, []))

    def test_a_place_is_left_once_its_step_closes(self):
        """A step that covers a city closes at its edge, far from the point it was sent to."""
        self.w.quest(7, GIVER, step(8, 4), step(9, 3, TAKER))
        c = self.char()
        c.active[7] = {"at": 0, "killed": {}}
        c.q.site, c.q.inside = lambda *a: (900.0, 0.0, -100.0, 1100.0, 500.0, 100.0), lambda box: ((1000.0, 0.0), 250.0)
        self.w.clock.hooks.append(lambda dt: c.x > 100 and 7 in c.active and c.active[7]["at"] == 0 and c.active[7].update(at=1))
        far = []
        self.w.clock.hooks.append(lambda dt: far.append(c.x))
        c.play(7)
        self.assertTrue(c.said("step 8 closed on the way"))
        self.assertLess(max(far), 400)
        self.assertIn(7, c.finished)
        self.assertIsNone(c.q.CLOSES[0])

    def test_a_repeatable_quest_of_the_queue_is_played_once(self):
        """It never enters the finished list, so it stays first in the queue."""
        self.w.quest(7, GIVER, step(8, 3, TAKER), again=True)
        self.w.quest(6, GIVER, step(9, 3, TAKER))
        c = self.char(args=(7, 6), finished=[19000])
        self.mains(c, until=lambda: 6 in c.finished, limit=900)

    def test_a_quest_the_game_starts_by_itself_is_waited_for(self):
        """No giver, not begun yet: the queue goes on to the next one and it keeps its two tries."""
        self.w.quest(7, 0, step(8, 3, TAKER))
        self.w.quest(6, GIVER, step(9, 3, TAKER))
        c = self.char(args=(7, 6), finished=[19000])
        self.mains(c, until=lambda: 6 in c.finished, limit=900)
        self.assertEqual(c.said("SKIPPED 7") + c.said("LATER 7"), [])

    def test_a_giver_on_an_island_in_the_sky_is_not_walked_to(self):
        """468,568: both stood under it for a minute and a half."""
        self.w.quest(7, GIVER, step(8, 3, TAKER))
        self.w.quest(6, GIVER, step(9, 3, TAKER))
        c = self.char(args=(7, 6), finished=[19000], sky={7})
        self.mains(c, until=lambda: 6 in c.finished, limit=900)
        self.assertEqual(c.said("accepted 7"), [])

    def test_a_known_sky_giver_is_left_out_from_far_away_too(self):
        c = self.char()
        c.on_quest_why = lambda task: {"state": "not_for_us", "reasons": [], "steps": [], "giver": {"way": "needs_teleport", "npc": 2259}}
        self.assertTrue(c.q.barred(1345))

    def test_with_wings_a_known_sky_giver_is_open(self):
        c = self.char()
        c.winged = True
        c.on_quest_why = lambda task: {"state": "ok", "reasons": [], "steps": [], "giver": {"way": "needs_teleport", "npc": 2259}}
        self.assertFalse(c.q.barred(1345))

    def test_flies_only_to_an_island_in_the_sky_and_down_from_it(self):
        c = self.char(pos=(0.0, 0.0))
        c.winged = True
        c.q.SPAWNS[2259], c.q.GROUND[600.0, 0.0] = [(600.0, 0.0)], 470.0
        flights = lambda: [kw for _, what, kw in c.asked if what == "job.start" and kw.get("fly")]
        self.took(lambda: c.q.reach((300.0, 0.0), 3))
        self.assertEqual(flights(), [])  # the ground is for the horse
        flown = []
        c.q.fly = lambda p: flown.append((p, c.q.a.walk))
        self.took(lambda: c.q.soar((600.0, 0.0)))
        self.assertEqual((flown, c.q.a.walk), ([((600.0, 0.0), False)], True))  # with the LP's rules, and back to its own
        c.x, c.z, c.y = 600.0, 0.0, 470.0
        self.assertTrue(c.q.by_wings_only((0.0, 0.0)))
        self.assertFalse(c.q.by_wings_only((610.0, 0.0)))  # along the island itself
        c.y = 200.0
        self.assertFalse(c.q.by_wings_only((0.0, 0.0)))  # under it, on the ground
        self.assertTrue(c.q.by_wings_only((600.0, 0.0)))

    def test_a_place_that_holds_the_horse_is_left_by_air(self):
        c = self.char(args=("--walk", "6"))
        c.q.wings = lambda: True
        c.q.GROUND.clear()
        c.x, c.z, c.env = 0.0, 0.0, 0
        self.assertFalse(c.q.by_wings_only((300.0, 0.0)))
        c.q.TANGLES[:] = [(10.0, 0.0, 60)]
        self.assertTrue(c.q.by_wings_only((300.0, 0.0)))
        self.assertFalse(c.q.by_wings_only((50.0, 0.0)))  # to an NPC beside it: on foot
        c.x = 200.0
        self.assertFalse(c.q.by_wings_only((500.0, 0.0)))

    def test_a_flight_of_auto_quest_is_landed_before_going_on(self):
        """581,764: 16 m over the NPC, "cannot be reached on foot"."""
        self.w.quest(7, GIVER, step(8, 3, TAKER))
        c = self.char(pos=(120.0, 0.0))
        c.active[7] = {"at": 0, "killed": {}}
        c.env = 2
        landed, send = [], c.on_payload_cmd

        def cmd(line):
            if line.split("\t")[0] == "land":
                landed.append(1)
                c.env = 0
            return send(line)

        c.on_payload_cmd = cmd
        self.took(lambda: c.q.at_npc(TAKER, lambda: 7 not in c.active, "taskreturn", 8, 0))
        self.assertEqual((landed, 7 in c.finished), ([1], True))

    def test_flies_up_to_an_npc_on_a_deck(self):
        """2584 at 665,969 stands 8 m up with no way on foot: both WBs skipped its quest."""
        c = self.char(pos=(0.0, 0.0))
        went, send = [], c.on_payload_cmd

        def cmd(line):
            if line.split("\t")[0] == "fly":
                c.env = 2
            return send(line)

        def land():
            c.env, c.y = 0, 208.0

        c.on_payload_cmd, c.q.land = cmd, land
        c.q.go = lambda p, near, flying=False: went.append(flying) or True
        c.q.HEIGHT[5] = 208.0
        self.took(lambda: self.assertFalse(c.q.come_down((5, 3.0, 0.0), [])))
        self.assertEqual(went, [False])  # no flyer worn
        c.winged, c.q.WINGS[0] = True, 0.0
        self.took(lambda: self.assertTrue(c.q.come_down((5, 3.0, 0.0), [])))
        self.assertEqual(went, [False, True, False])

    def test_rises_to_the_surface_before_the_wings(self):
        """Under the deck of 7130 at 649,560 both WBs swam until the stall: wings are refused under water."""
        c = self.char(pos=(0.0, 0.0))
        c.env, c.y, rose, send = 1, 211.0, [], c.on_payload_cmd

        def cmd(line):
            w = line.split("\t")
            if w[0] == "hold" and int(w[1]) > 0:
                rose.append(1)
            if w[0] == "fly" and rose:
                c.env = 2
            return send(line)

        c.on_payload_cmd = cmd
        self.took(lambda: self.assertFalse(c.q.take_off()))
        self.assertEqual(rose, [])  # no flyer worn
        c.winged, c.q.WINGS[0] = True, 0.0
        self.took(lambda: self.assertTrue(c.q.take_off()))

    def test_a_stone_down_from_the_roof_over_an_npc(self):
        c = self.char(pos=(0.0, 0.0))
        c.y, c.q.HEIGHT[5], c.env, used = 215.0, 200.0, 0, []

        def stone(p, stuck=False):
            used.append(stuck)
            c.y = 200.0
            return True
        c.q.stone, c.q.reach = stone, lambda p, near: True
        self.took(lambda: self.assertTrue(c.q.come_down((5, 3.0, 0.0), [])))
        self.assertEqual(used, [True])
        c.q.go = lambda p, near, flying=False: True
        self.took(lambda: c.q.come_down((5, 3.0, 0.0), []))
        self.assertEqual(used, [True])  # below or level with it no stone helps

    def test_hovers_down_to_a_teleporter_with_no_way_on_foot(self):
        c = self.char(args=("--cls", "4"), pos=(0.0, 0.0))
        q, down, asked, flights = c.q, [], [], []
        hop = {"npc": 7427, "map": [400.0, 550.0]}

        real = q.D.ask

        def ask(op, *reply, **k):
            if not op.startswith("job."):
                return real(op, *reply, **k)
            if k.get("dry_run"):
                return {"what": {"fee": 1000, "route": {"hops": [hop]}}}
            if op == "job.start":
                asked.append(op)
                if len(asked) == 2:
                    c.x = 5000.0  # taken there
                return {"job": {"state": "failed", "reason": "blocked"} if len(asked) == 1 else {"state": "done"}}
            return {"job": {"state": "done"}}

        q.D.ask, q.wings, q.npcs = ask, lambda: True, lambda tids: [(5, 0.0, 0.0)]
        q.climb_to, q.clear_foes, q.close_window, q.alight = lambda n: None, lambda: False, lambda: None, lambda: None
        q.hover_in, q.cli = lambda n: down.append(n) or True, lambda *w: flights.append(w)
        self.took(lambda: self.assertTrue(q.by_teleporter("x", 1, (5000.0, 0.0))))
        self.assertEqual((len(down), len(asked), flights), (1, 2, []))

    def test_gathers_three_items_from_the_one_plant(self):
        c = self.char(pos=(0.0, 0.0))
        q, got = c.q, [0]
        q.PLANTS[77], q.SPAWNS[35806] = 35806, [(0.0, 0.0)]
        q.wanted = lambda root, step: [35802 if got[0] < 3 else 0]
        q.leaf_id, q.bag = lambda step: 77, lambda item: got[0]
        q.plants = lambda plant: [(1, 35806, 0.0, 0.0, 0.0)]
        q.stone, q.fly, q.reach, q.clear_foes = (lambda *p, **k: True), (lambda p: True), (lambda *p: True), lambda: False
        send = c.on_payload_cmd

        def cmd(line):
            if line.startswith("gather"):
                got[0] += 1
                line = "stop"  # the plants of the simulator are not these
            return send(line)

        c.on_payload_cmd = cmd
        self.took(lambda: q.collect(77, 77, math.inf))
        self.assertEqual(got[0], 3)

    def test_a_wb_flies_over_the_killers_of_arcadia(self):
        c = self.char(args=("--cls", "4"), pos=(0.0, 0.0))
        c.q.SPAWNS[7077] = [(100.0, 10.0), (120.0, -20.0), (140.0, 5.0)]
        self.assertTrue(c.q.among_killers((300.0, 0.0), (0.0, 0.0)))
        self.assertFalse(c.q.among_killers((0.0, 300.0), (0.0, 0.0)))  # another way
        self.assertFalse(c.q.among_killers((120.0, 0.0), (80.0, 0.0)))  # a few steps of a hunt
        flown = []
        c.q.soar, c.q.wings = lambda p: flown.append(p) or True, lambda: True
        self.took(lambda: self.assertTrue(c.q.ride((300.0, 0.0))))
        self.assertEqual(flown, [(300.0, 0.0)])

    def test_a_wb_goes_down_a_gap_in_the_roof(self):
        c = self.char(args=("--cls", "4"), pos=(0.0, 0.0))
        c.y, c.q.HEIGHT[5], c.env, way = 228.0, 219.5, 0, []

        def fly(goal, near, seconds):
            way.append(goal)
            c.x, c.y, c.z = goal
            return True

        def off():
            c.env = 2
            return True

        def land():
            c.env, c.y = 0, 219.5

        c.q.surface = lambda p, top: (227.0, 1.0) if p[1] < 5 else None  # the roof ends 5 m to the north, over water
        c.q.take_off, c.q.land, c.q.air_to = off, land, fly
        self.took(lambda: self.assertTrue(c.q.come_down((5, 0.0, 0.0), [])))
        self.assertEqual(len(way), 3)
        self.assertTrue(way[0][2] >= 5 and way[0][1] > 240)
        self.assertEqual(way[1][::2], way[0][::2])  # straight down the gap
        self.assertEqual(way[2], (0.0, 221.5, 0.0))

    def test_a_wb_fights_beside_its_target_in_the_air(self):
        c = self.char(args=("--cls", "4"), pos=(0.0, 0.0))
        c.env, c.y, life, sent = 2, 300.0, [3000], []
        c.q.air_foe = lambda n: ((20.0, 300.0, 0.0), life[0])
        send = c.on_payload_cmd

        def cmd(line):
            w = line.split("\t")
            sent.append(w[0])
            if w[0] == "flyto":
                c.x, c.z, c.y = map(float, w[1:4])
            if w[0] in ("cast", "attack"):
                self.assertLess(20.0 - c.x, 3.3)  # the hammer reaches 3 m
                self.assertNotEqual(w[1:2], ["19"])
                life[0] -= 400
            return send(line)

        c.on_payload_cmd = cmd
        self.took(lambda: self.assertTrue(c.q.air_kill(9)))
        self.assertTrue({"flyto", "cast", "attack"} <= set(sent))

    def test_a_place_step_closes_by_walking_inside_it(self):
        c = self.char(args=("--cls", "4"), pos=(0.0, 0.0))
        gone = lambda: math.dist((c.x, c.z), (0.0, 0.0)) > 2  # as in the game: nothing for who stands where it landed
        self.assertFalse(gone())
        self.took(lambda: self.assertTrue(c.q.closes_walking((0.0, 0.0), gone)))

    def test_a_wb_whose_blows_are_refused_goes_onto_its_target(self):
        c = self.char(args=("--cls", "4"), pos=(18.0, 0.0))
        c.env, c.y, life = 2, 300.0, [2000]
        c.q.air_foe = lambda n: ((20.0, 300.0, 0.0), life[0])
        send = c.on_payload_cmd

        def cmd(line):
            w = line.split("\t")
            if w[0] == "flyto":
                c.x, c.z, c.y = map(float, w[1:4])
            if w[0] in ("cast", "attack") and c.x > 19:  # not from 2 m
                life[0] -= 400
            return send(line)

        c.on_payload_cmd = cmd
        self.took(lambda: self.assertTrue(c.q.air_kill(9)))

    def test_breathes_after_a_fight_before_the_trip(self):
        q = self.char(args=("--cls", "4")).q
        hp, looks = [2300], []
        q.on_us = lambda: set()

        def look():
            looks.append(hp[0])
            hp[0] += 400
            return {"vitals": {"hp": looks[-1], "max_hp": 4600}}

        q.state = look
        self.took(q.breathe)
        self.assertGreaterEqual(looks[-1], 4600 * 0.8)
        looks.clear()
        hp[0], q.on_us = 2300, lambda: {7048}  # hit again: no standing there
        self.took(q.breathe)
        self.assertEqual(looks, [])

    def test_a_wb_picks_the_lone_flying_target(self):
        live = [(1, 20.0, 0.0), (2, 24.0, 0.0), (3, 50.0, 0.0)]
        for cls, want in (("4", 3), ("7", 1)):
            q = self.char(args=("--cls", cls)).q
            q.HEIGHT.update({1: 300.0, 2: 300.0, 3: 300.0})
            self.assertEqual(q.air_choice(live, (0.0, 300.0, 0.0))[0], want)

    def test_a_wb_leaves_two_in_the_air_early(self):
        q = self.char(args=("--cls", "4")).q
        two = [{"distance_m": 3.0}, {"distance_m": 9.0}]
        for hp, foes, want in ((2500, two, True), (2500, two[:1], False), (4000, two, False)):
            self.assertEqual(q.air_pressed({"vitals": {"hp": hp, "max_hp": 4600}, "attackers": foes}), want)

    def test_talks_hovering_beside_an_npc(self):
        """3894 at 671,964, 30 m over the ground: both WBs hovered 1 m from it and gave its quest up."""
        c = self.char(pos=(0.0, 0.0))
        c.env, c.y, c.q.HEIGHT[5] = 2, 202.0, 200.0
        self.assertTrue(c.q.level_with((5, 1.0, 0.0)))
        c.y = 209.0
        self.assertFalse(c.q.level_with((5, 1.0, 0.0)))

    def test_lands_where_the_deck_goes_on(self):
        c = self.char(pos=(0.0, 0.0))
        c.q.surface = lambda q, top: (208.0 if q[1] < 3 else 200.0, 1.0)  # the deck ends 3 m past the NPC
        x, z = c.q.deck_middle((0.0, 0.0), 208.0)
        self.assertLess(z, 3)
        c.q.surface = lambda q, top: None
        self.assertEqual(c.q.deck_middle((0.0, 0.0), 208.0), (0.0, 0.0))

    def test_auto_quest_hunts_only_for_the_quest_of_the_hunt(self):
        c = self.char()
        c.q.FOCUS[0] = 7
        c.q.quest_mode(True)
        self.assertEqual(c.hunted, [7])
        c.q.quest_mode(False)
        self.assertEqual(c.only, [])

    def test_flies_where_no_way_by_land_is_found(self):
        c = self.char(pos=(0.0, 0.0))
        c.searching = math.inf
        flown = []
        c.q.fly = lambda p: (flown.append(p), setattr(c, "x", p[0]))
        self.took(lambda: self.assertFalse(c.q.ride((300.0, 0.0))))
        self.assertEqual(flown, [])  # no flyer worn
        c.winged, c.q.WINGS[0] = True, 0.0
        self.took(lambda: self.assertFalse(c.q.ride((300.0, 0.0), patience=12)))
        self.assertEqual(flown, [])
        self.took(lambda: self.assertTrue(c.q.ride((300.0, 0.0))))
        self.assertEqual(flown, [(300.0, 0.0)])
        c.searching, c.unreachable, c.x = 0.0, True, 0.0  # 239,647, 2026-12-25: refused at once, it took off and landed until the stall
        self.took(lambda: self.assertTrue(c.q.ride((300.0, 0.0))))
        self.assertEqual(len(flown), 2)
        c.unreachable, c.x, c.boxed = False, 0.0, True  # sets out and is blocked, with no stone to spare
        self.took(lambda: self.assertTrue(c.q.ride((300.0, 0.0), patience=12)))
        self.assertEqual(len(flown), 3)
        c.x = 272.0  # outside the palisade, 28 m from the NPC
        self.took(lambda: self.assertTrue(c.q.ride((300.0, 0.0))))
        self.assertEqual(len(flown), 4)

    def test_still_falling_on_the_island_is_not_a_failed_flight(self):
        c = self.char(pos=(600.0, 0.0))
        c.q.SPAWNS[2259], c.q.GROUND[600.0, 0.0] = [(600.0, 0.0)], 470.0
        looks, seen = [497.0, 485.0, 470.0], c.on_status

        def falling():
            c.y = looks.pop(0) if len(looks) > 1 else looks[0]
            return seen()

        def fly(p):
            c.on_status = falling

        c.q.fly = fly
        self.assertTrue(c.q.soar((600.0, 0.0)))

    def test_timed_quests_are_offered_only_when_begun(self):
        self.w.quest(7, GIVER, step(8, 3, TAKER), windows=2)
        self.w.quest(6, GIVER, step(9, 3, TAKER))
        c = self.char(offered=[7, 6])
        self.assertEqual(c.q.offers(set()), [(6, False)])
        c.active[7] = {"at": 0, "killed": {}}
        self.assertEqual(c.q.offers(set()), [(7, True), (6, False)])
        self.assertEqual(c.q.offers({7}), [(6, False)])

    def test_quests_of_other_classes_are_not_offered(self):
        self.w.quest(7, GIVER, step(8, 3, TAKER), cls=(7,))
        self.w.quest(6, GIVER, step(9, 3, TAKER), cls=(1, 4))
        self.assertEqual(self.char(offered=[7, 6]).q.offers(set()), [(6, False)])

    def test_a_patrol_that_finds_nothing_is_not_left_alone_for_ever(self):
        self.w.quest(7, GIVER, step(9, 1, GIVER, kill={WOLF: 4}))
        self.w.npc(WOLF, 300, 0)
        self.w.pack_of(WOLF, 8, 372, 0, respawn=60)  # out of the reach of Auto Farm, but in sight
        c = self.char()
        c.active[7] = {"at": 0, "killed": {}}
        status = c.on_status

        def patrols():
            r = status()
            if r["status"]["farm"]["phase"] == "seeking":
                r["status"]["farm"]["phase"], r["status"]["nav"] = "returning", {"status": 1}
            return r
        c.on_status = patrols
        c.q.npcs = lambda ids: [(m.id, *m.pos) for m in self.w.mobs if m.alive and m.tid in ids and c.near(m.pos)]
        c.q.hunt(7, 9, self.w.clock.now + 400)
        self.assertGreaterEqual(c.active[7]["killed"][WOLF], 4)

    def test_two_together_go_to_a_monster_far_from_both(self):
        self.w.quest(7, GIVER, step(9, 1, GIVER, kill={WOLF: 4}))
        self.w.npc(WOLF, 300, 0)
        self.w.pack_of(WOLF, 8, 385, 0, respawn=60)
        c = self.char(partner=3)
        c.active[7] = {"at": 0, "killed": {}}
        c.q.PAIR["rank"] = 1
        self.w.keep_pair(3, quest=7, rank=1, pos=[300, 0])
        c.q.npcs = lambda ids: [(m.id, *m.pos) for m in self.w.mobs if m.alive and m.tid in ids and c.near(m.pos)]
        c.q.hunt(7, 9, self.w.clock.now + 400)
        self.assertGreaterEqual(c.active[7]["killed"][WOLF], 4)

    def test_death_in_a_hunt(self):
        """It comes back, takes the hunt up again and the quest is not counted as failed."""
        self.w.quest(7, GIVER, step(9, 1, GIVER, kill={WOLF: 4}))
        self.w.npc(WOLF, 300, 0)
        self.w.pack_of(WOLF, 8, 300, 0, respawn=60)
        c = self.char(args=(7,), finished=[19000])
        self.w.clock.hooks.append(lambda dt: c.active and c.active[7]["killed"].get(WOLF) == 2 and not c.said("DIED") and setattr(c, "hp", 0))
        self.mains(c, until=lambda: 7 in c.finished, limit=1800)
        self.assertEqual((len(c.said("DIED")), c.said("LATER")), (1, []))


class Partner(Case):
    def test_waits_until_the_partner_is_as_far(self):
        c = self.char(partner=3)
        mate = self.w.keep_pair(3, quest=7, rank=1, stage=0)
        t0 = self.w.clock.now
        self.w.clock.hooks.append(lambda dt: self.w.clock.now > t0 + 60 and mate.update(stage=1))
        self.assertTrue(58 < self.took(lambda: c.q.abreast(7, 1, 1, "x")) < 63)
        self.assertTrue(self.took(lambda: c.q.abreast(7, 1, 1, "x")) < 1)
        self.assertTrue(self.took(lambda: c.q.abreast(7, 1, 0, "x")) < 1)

    def test_no_use_waiting(self):
        c = self.char(partner=3)
        for mate in ({"over": [7]}, {"t": self.w.clock.now - 400, "quest": 7}, {"waiting": True, "n": 5, "quest": 0}):
            self.w.pair(3, **mate)
            self.assertTrue(self.took(lambda: c.q.abreast(7, 1, 1, "x")) < 1, mate)

    def test_a_restart_is_waited_for(self):
        c = self.char(partner=3)
        self.w.pair(3, quest=7)  # writes no more
        self.assertTrue(295 < self.took(lambda: c.q.abreast(7, 1, 1, "x")) < 310)
        self.w.pair(3, quest=7)
        with (self.w.root / "runs/account-3/quest-run.lock").open("w") as f:  # paused, but its runner lives
            fcntl.flock(f, fcntl.LOCK_EX)
            self.assertTrue(self.took(lambda: c.q.abreast(7, 1, 1, "x")) > 800)

    def test_a_place_the_partner_gave_up_before_is_tried_again(self):
        c = self.char(partner=3)
        self.w.pair(3, lost=[[400.0, 0.0]])
        c.q.ride((400.0, 0.0))
        self.assertFalse(c.said("the partner found no way"))
        self.assertLess(abs(c.x - 400), 8)

    def test_a_place_the_partner_gives_up_meanwhile_ends_the_trip(self):
        c = self.char(partner=3)
        t0 = self.w.clock.now
        self.w.clock.hooks.append(lambda dt: self.w.clock.now > t0 + 5 and self.w.pair(3, lost=[[900.0, 0.0]]))
        c.q.ride((900.0, 0.0))
        self.assertTrue(c.said("the partner found no way"))

    def test_five_minutes_dead_or_fifteen_in_all(self):
        c = self.char(partner=3)
        mate = self.w.keep_pair(3, quest=7, dead=True)
        self.assertTrue(299 < self.took(lambda: c.q.abreast(7, 1, 1, "x")) < 303)
        mate["dead"] = False
        self.assertTrue(899 < self.took(lambda: c.q.abreast(7, 1, 1, "x")) < 903)

    def test_helps_with_the_partner_s_monsters(self):
        c = self.char(partner=3)
        mate = self.w.keep_pair(3, quest=7, rank=1, stage=0, pos=[60, 0])
        wolves, bears = self.w.pack_of(WOLF, 3, 60, 5), self.w.pack_of(BEAR, 2, 60, 5)
        self.w.clock.hooks.append(lambda dt: not any(m.alive for m in wolves) and mate.update(stage=1))
        self.assertTrue(self.took(lambda: c.q.abreast(7, 1, 1, "x", near={WOLF})) < 60)
        self.assertTrue(all(m.alive for m in bears))
        self.assertIsNone(c.farm)

    def test_death_while_helping_does_not_leave_auto_farm_on(self):
        c = self.char(partner=3)
        self.w.keep_pair(3, quest=7, rank=1, stage=0, pos=[0, 0])
        t0 = self.w.clock.now
        self.w.clock.hooks.append(lambda dt: self.w.clock.now > t0 + 20 and not c.said("DIED") and setattr(c, "hp", 0))
        self.assertRaises(c.q.Died, c.q.abreast, 7, 1, 1, "x", near={WOLF})
        c.q.quest_mode(False)  # what `main` does then
        self.assertIsNone(c.farm)

    def test_hit_while_waiting_it_fights_back(self):
        self.w.quest(7, GIVER, step(8, 3, TAKER))
        c = self.char(partner=3)
        mate, t0 = self.w.keep_pair(3, quest=7), self.w.clock.now
        self.w.clock.hooks.append(lambda dt: self.w.clock.now > t0 + 60 and mate.update(rank=1))
        foe = self.attack(c, dmg=20)
        c.q.abreast(7, 1, 0, "x")
        self.assertFalse(foe[0].alive or c.auto)

    def test_the_same_choice_on_both_sides(self):
        q = self.char(partner=3).q
        base = {"queued": False, "begun": [], "open": [], "over": []}
        a, b = {**base, "who": 1, "done": 5, "pick": 1}, {**base, "who": 3, "done": 4, "pick": 2}

        def both(want, x, y):
            self.assertEqual((q.decide(x, y), q.decide(y, x)), (want, want))
        both(2, a, b)  # the pick of the one behind
        both(1, {**a, "queued": True}, b)
        both(8, {**a, "begun": [9, 8], "open": [9, 8]}, {**b, "begun": [8], "open": [8]})  # begun by both
        both(9, {**a, "begun": [9], "open": [9]}, {**b, "open": [9]})
        both(9, {**a, "begun": [9], "open": [9]}, {**b, "over": [9]})  # the other has finished it: it waits

    def test_catches_up_without_a_meeting(self):
        c = self.char(partner=3)
        self.w.pair(3, over=[9])
        t = []
        self.assertTrue(self.took(lambda: t.append(c.q.together(pick=5, queued=False, done=1, begun=[], open=[5, 9], over=[]))) < 1)
        self.assertEqual(t, [9])

    def test_a_repeatable_quest_just_done_is_not_joined(self):
        """The partner has met this side and still shows its last quest; that one is open again here."""
        c = self.char(partner=3)
        seen = lambda: c.q.PAIR["n"]
        self.w.clock.hooks.append(lambda dt: self.w.pair(3, n=5, saw=seen(), quest=9, waiting=False, who=3, pick=6, queued=True, done=1, open=[6, 9]))
        self.assertEqual(c.q.together(pick=9, queued=False, done=2, begun=[], open=[9, 6], over=[]), 6)


class Gear(Case):
    def rings(self, worn, *bag):
        c = self.char()
        c.q.RINGS.update({1: (13, 1), 2: (17, 1), 3: (15, 1), 4: (24, 1), 5: (99, 90)})
        c.worn.update(worn)
        for t in bag:
            c.give(t)
        return c

    def test_the_best_rings(self):
        c = self.rings({}, 1, 4, 2, 5)
        c.q.wear_rings()
        self.assertEqual({c.worn[9], c.worn[10]}, {4, 2})  # 5 is above its level

    def test_magic_defence_counts_for_pendants_and_belts(self):
        c = self.rings({}, 1)

        def record(physical, *magic):
            data = bytearray(0x494)
            struct.pack_into("<i", data, 0x200, physical)
            for k, v in enumerate(magic):
                struct.pack_into("<i", data, 0x208 + 8 * k, v)
            return bytes(data)
        self.assertEqual(c.q.guard_of(record(48), 0), 48)
        self.assertEqual(c.q.guard_of(record(0, 147, 147, 147, 147, 147), 0), 147)
        self.assertEqual(c.q.guard_of(record(0, 147), 0), 0)  # one element alone protects from little

    def test_no_ring_that_is_no_better(self):
        c = self.rings({9: 4, 10: 2}, 1, 3)
        c.q.wear_rings()
        self.assertEqual(c.verbs("useitem"), [])

    def test_a_swap_of_the_wrong_finger_is_undone(self):
        """The Client puts it on finger 9, where the better one is."""
        c = self.rings({9: 2, 10: 1}, 3)
        for _ in range(3):
            c.q.wear_rings()
        self.assertGreaterEqual(sum(c.q.RINGS[c.worn[k]][0] for k in (9, 10)), 30)

    def test_pendant_and_belt_by_defence(self):
        c = self.char(worn={2: 21})
        c.q.TRINKETS.update({21: (2, 5, 1), 22: (2, 9, 1), 23: (2, 50, 90), 31: (5, 4, 1), 32: (5, 7, 1)})
        for t in (31, 22, 23, 32):
            c.give(t)
        c.q.wear_trinkets()
        self.assertEqual(c.worn, {2: 22, 5: 32})
        c.q.wear_trinkets()
        self.assertEqual(len(c.verbs("useitem")), 2)

    def test_heavy_gear_only_when_it_can_be_worn(self):
        c = self.char(worn={0: 40})
        c.q.GEAR.update({40: (0, 10, 1, 5, 5, 0, 0), 41: (0, 20, 19, 70, 16, 0, 0), 42: (0, 90, 20, 5, 5, 0, 0),
                         43: (0, 91, 1, 71, 5, 0, 0), 44: (0, 92, 1, 5, 17, 0, 0), 45: (0, 8, 1, 5, 5, 0, 0)})
        for t in (42, 43, 44, 45, 41):
            c.give(t)
        c.q.wear_heavy()
        self.assertEqual((c.worn, len(c.verbs("useitem"))), ({0: 41}, 1))

    def test_reward_by_strength(self):
        c = self.char()
        c.q.GEAR.update({40: (0, 10, 1, 30, 5, 0, 0), 41: (0, 5, 1, 60, 5, 0, 0)})
        award = lambda *items: {"awards": [{"choose": True, "rewards": [{"choice": i, "items": [{"item": t}]} for i, t in enumerate(items)]}]}
        c.cli["quest"] = award(99, 40, 41)
        self.assertEqual(c.q.best_reward(7), 2)
        c.cli["quest"] = award(99, 98)
        self.assertEqual(c.q.best_reward(7), 0)
        c.cli["quest"] = {}
        self.assertEqual(c.q.best_reward(7), 0)

    def test_points_to_what_the_gear_needs_and_the_rest_vit(self):
        c = self.char(points=10)
        c.stats.update(str=50, agi=10)
        c.q.heavy_needs = lambda: {n: (52, 11) for n in range(1, 121)}
        c.q.spend_points()
        self.assertEqual((c.stats, c.points), ({"str": 52, "agi": 11, "int": 5, "vit": 37}, 0))

    @unittest.skipUnless(sim.ELEMENTS.exists(), "no game data")
    def test_points_with_the_real_gear(self):
        """From level 1 to 88 with 5 a level, STR and AGI are always there for the gear of the level, none to spare in INT."""
        c = self.char()
        c.q.GEAR.clear()
        (self.w.root / "The Classic PW 1.4.4/data").mkdir(parents=True)
        (self.w.root / "The Classic PW 1.4.4/data/elements.data").symlink_to(sim.ELEMENTS)
        needs, st, ag, vit = c.q.heavy_needs(), 5, 5, 5
        for level in range(2, 89):  # from 89 on it falls short: AGI's jump at 95 takes the points first
            s_, a_, v = c.q.heavy_split(level, st, ag, 5, needs)
            self.assertTrue(min(s_, a_, v) >= 0 and s_ + a_ + v == 5)
            st, ag, vit = st + s_, ag + a_, vit + v
            self.assertTrue(st >= needs[level][0] and ag >= needs[level][1], (level, st, ag, needs[level]))
        self.assertGreater(vit, 100)


class Collect(Case):
    def test_the_plant_of_a_step_is_read_from_the_game_s_data(self):
        c = self.char()
        f = c.q.ROOT / "The Classic PW 1.4.4/data/elements.data"
        f.parent.mkdir(parents=True, exist_ok=True)
        rec = bytearray(0x200)
        rec[0:4], rec[8:40] = (8591).to_bytes(4, "little"), "Erva do Desvio".encode("utf-16le").ljust(32, b"\0")
        rec[0x1B8:0x1BC] = (2422).to_bytes(4, "little")
        f.write_bytes(b"\0" * 64 + (2422).to_bytes(4, "little") + b"\0" * 700 + bytes(rec))
        self.assertIsNone(c.q.plant_of(2422))  # nowhere on the map
        c.q.SPAWNS[8591] = [(1690.0, -1480.0)]
        self.assertEqual(c.q.plant_of(2422), 8591)
        self.assertIsNone(c.q.plant_of(2423))

    def setUp(self):
        super().setUp()
        self.w.npc(6768, 30, 0)
        self.w.npc(6769, 60, 0)
        self.w.quest(7, GIVER, step(1936, 2, TAKER, item=(5367, 1)))

    def gatherer(self, *herbs, **has):
        self.w.herbs = list(herbs)
        c = self.char(**has)
        c.active[7] = {"at": 0, "killed": {}}
        return c

    def collect(self, c):
        return c.q.collect(7, 1936, self.w.clock.now + 3600)

    def test_only_the_own_race_s_plant_on_foot_and_to_the_end(self):
        c = self.gatherer((6768, 30, 0), (6769, 60, 0), riding=True, gather_s=40)
        self.collect(c)
        self.assertEqual((c.bag(5367), [v[1] for v in c.verbs("gather")]), (1, ["1"]))
        self.assertFalse(c.riding)

    def test_nothing_left_to_do(self):
        c = self.gatherer((6769, 60, 0))
        c.q.wanted, have = lambda *a, n=[]: [5367] if n.append(1) or len(n) == 1 else [], c.x  # it arrives right after the first look
        self.collect(c)
        self.assertEqual((c.x, c.verbs("gather")), (have, []))

    def test_no_gathering_under_attack(self):
        c = self.gatherer((6769, 60, 0))
        c.q.reach = lambda p, *a: (setattr(c, "x", p[0]), self.attack(c), c.clock.sleep(1), True)[3]
        self.collect(c)
        self.assertEqual(c.bag(5367), 1)
        order = [(w, k.get("line", "")) for _, w, k in c.asked if w in ("farm.start",) or "gather" in str(k)]
        self.assertEqual(order[0][0], "farm.start", order)

    def test_an_ordinary_mine_is_gathered_only_when_it_is_the_one_asked_for(self):
        c = self.gatherer((6768, 30, 0), (6769, 60, 0))
        c.q.COMMON = {6768, 6769}
        self.assertEqual([h[1] for h in c.q.plants(6769)], [6769])
        self.collect(c)
        self.assertEqual(c.bag(5367), 1)

    def test_a_plant_under_the_sea_is_swum_to(self):
        c = self.gatherer((6769, 60, 0))
        c.env, c.q.a.walk = 1, False
        c.q.fly = c.q.reach = lambda *a: self.fail("it cannot take off from the water")
        c.q.fly = lambda p: None
        self.collect(c)
        self.assertEqual(c.bag(5367), 1)

    def test_several_of_the_item_one_from_each_plant(self):
        c = self.gatherer((6769, 60, 0), (6769, 120, 0))
        c.q.SPAWNS[6769] = [(60, 0), (120, 0)]
        c.q.wanted = lambda *a: [5367] if c.bag(5367) < 2 else []
        t0 = c.clock.time()
        self.collect(c)
        self.assertEqual(c.bag(5367), 2)
        self.assertLess(c.clock.time() - t0, 150)

    def test_a_second_round(self):
        c = self.gatherer()
        t0 = self.w.clock.now
        self.w.npc(6769, 60, 0)
        c.q.SPAWNS[6769] = [(60, 0), (300, 0)]
        self.w.clock.hooks.append(lambda dt: self.w.clock.now > t0 + 40 and self.w.herbs == [] and self.w.herbs.append((6769, 60, 0)))
        self.collect(c)
        self.assertEqual(c.bag(5367), 1)

    def test_not_found(self):
        c = self.gatherer()
        self.assertRaisesRegex(c.q.Skip, "not found", self.collect, c)

    def test_the_second_round_gathers_after_a_first_one_of_failures(self):
        """Three tries for a kind in both rounds together: with three places the second round only walks."""
        places = [(60, 0), (180, 0), (300, 0)]
        c = self.gatherer(*[(6769, *p) for p in places])
        c.q.SPAWNS[6769] = places
        self.w.clock.hooks.append(lambda dt: setattr(c, "gathers", len(c.verbs("gather")) > 3))
        self.collect(c)


class Boxes(Case):
    def boxed(self, **has):
        c = self.char(**has)

        def use(_, t):
            c.take(t)
            c.give({24390: 24389, 24389: 24391, 24391: 24392}[t])
        c.cli.update(use=use, char=lambda *a: {"bag": [{"item": v[0]} for v in c.bags.values()]})
        c.give(24390)
        return c

    def test_opens_up_to_its_level(self):
        c = self.boxed()
        c.q.boxes()
        self.assertEqual((c.bag(24392), len(c.said("BOX DONE"))), (1, 3))  # the next one is for level 20

    def test_needs_six_free_slots(self):
        c = self.boxed()
        for t in range(34):
            c.give(1000 + t)
        c.q.boxes()
        self.assertEqual(c.bag(24390), 1)
        c.take(1000)
        c.q.boxes()
        self.assertEqual(c.bag(24390), 0)

    def test_fetches_the_first_one_once(self):
        self.w.npc(3517, 50, 0)
        c = self.char(finished=[19000])
        c.q.boxes()
        self.assertEqual(c.sent, [])


class Together(Case):
    """Both runners, whole, one beside the other."""

    def hunt(self, wolves=12, **has):
        self.w.quest(7, GIVER, step(9, 1, TAKER, kill={WOLF: 4}))
        self.w.npc(WOLF, 300, 0)
        self.w.pack_of(WOLF, wolves, 300, 0, respawn=60)
        a, b = self.two("--suggest", 900, **has)
        a.offered = b.offered = [7]
        return a, b

    def test_a_hunt_in_step(self):
        a, b = self.hunt()
        self.mains(a, b, until=lambda: 7 in a.finished and 7 in b.finished, limit=900)
        self.assertLess(max(self.waits(a) + self.waits(b) + [0]), 60)

    def test_count_done_quiet_kin_near_stone_wanted_partner_at_the_npc(self):
        self.w.quest(7, GIVER, step(9, 1, TAKER, kill={WOLF: 2}))
        self.w.npc(WOLF, 900, 0)
        self.w.waypoints = [("Vila", 220, 0)]
        c = self.char(partner=3, pos=(900, 0))
        c.give(STONE, 20)
        c.active[7] = {"at": 0, "killed": {WOLF: 2}}
        self.w.keep_pair(3, quest=7, rank=1, stage=2, pos=[200, 0])
        foe, quiet = self.attack(c), self.w.pack_of(WOLF, 4, 905, 5)
        took = self.took(lambda: c.play(7))
        self.assertEqual((c.finished, len(c.verbs("stone")), foe[0].alive), ([7], 1, False))
        self.assertTrue(all(m.alive for m in quiet))
        self.assertLess(took, 60)

    def test_one_dies_in_the_hunt(self):
        a, b = self.hunt(wolves=8)
        self.w.clock.hooks.append(lambda dt: b.active and b.active[7]["killed"].get(WOLF) == 1 and not b.said("DIED") and setattr(b, "hp", 0))
        self.mains(a, b, until=lambda: 7 in a.finished and 7 in b.finished, limit=1800)
        self.assertEqual((len(b.said("DIED")), a.said("LATER") + b.said("LATER")), (1, []))
        self.assertLess(max(self.waits(a) + self.waits(b)), 300)

    def test_one_stalls_on_the_way_while_the_other_waits(self):
        a, b = self.hunt()
        self.w.clock.hooks.append(lambda dt: setattr(b, "stuck", bool(b.active) and b.x > 120 and not b.said("LATER 7")))
        self.mains(a, b, until=lambda: 7 in a.finished and 7 in b.finished, limit=3000)
        self.assertEqual((len(b.said("LATER 7")), a.said("LATER") + a.said("SKIPPED")), (1, []))

    def refused_on_one_side(self):
        a, b = self.hunt()
        b.refuses = {7}
        self.w.quest(6, GIVER, step(16, 3, TAKER))
        return a, b

    def test_a_refusal_on_one_side_does_not_hold_the_other(self):
        a, b = self.refused_on_one_side()
        a.offered = b.offered = [7, 6]
        self.mains(a, b, until=lambda: 6 in a.finished and 6 in b.finished, limit=3000)
        self.assertIn(7, a.finished)
        self.assertLess(max(self.waits(a) + self.waits(b)), 60)

    def test_a_refusal_then_an_old_quest_does_not_hold_the_other(self):
        """After the refusal it catches up with a quest the partner has: it never says that it gave this one up."""
        self.w.npc(12, 4000, 0)
        a, b = self.refused_on_one_side()
        self.w.quest(6, GIVER, step(16, 3, 12))  # a long way
        a.finished.append(6)
        self.w.clock.hooks.append(lambda dt: b.said("SKIPPED 7") and b.offered.append(6) if 6 not in b.offered else None)
        self.mains(a, b, until=lambda: 7 in a.finished, limit=3600)
        self.assertLess(max(self.waits(a) + [0]), 120)

    def test_a_refused_quest_does_not_come_back_through_the_partner(self):
        """`decide` falls back to the pick of the one behind, without asking whether the other can take it."""
        a, b = self.two("--suggest", 900)
        self.w.quest(7, GIVER, step(8, 3, TAKER), windows=2)
        self.w.quest(6, GIVER, step(16, 3, TAKER))
        a.offered = b.offered = [6]
        a.active[7] = {"at": 0, "killed": {}}
        a.exp, b.refuses = 0, {7}
        self.mains(a, b, until=lambda: 6 in a.finished and 6 in b.finished, limit=3000)
        self.assertEqual(b.said("SKIPPED 7"), [])


class CrazyStone(Case):
    """Pedra Doida: one quest for each level, five jades to buy, the last step goes back to its giver."""
    JADES = [51, 52]

    def stones(self, *levels, price=620, partner=False, level=19, book=None):
        self.w.npc(27, 200, 0)
        self.w.npc(26, 100, 100)
        self.w.quest(6, GIVER, step(60, 3, 26))
        for n in levels:
            self.w.quest(100 + n, GIVER, step(1000 + n, 2, 27, item=(51, 1)), step(2000 + n, 5, GIVER), level=(n, n))
        out = []
        for i in (1, 3) if partner else (1,):
            c = self.char(account=i, partner=(4 - i) * partner, args=(6,), finished=[19000], level=level)
            c.q.CRAZY.update({n: (100 + n, self.JADES) for n in levels})
            if book:
                c.q.CRAZY_BOOK.write_text(json.dumps(book))
            c.spent, c.searched, c.refusals, c.takes_gold, real = [], 0, 0, 0, c.q.cli

            def cli(*w, c=c, real=real, **kw):
                if w[0] == "market":
                    if self.w.clock.now - c.searched < 2:  # what the server does to a search right after another
                        return {}
                    c.searched = self.w.clock.now
                    return {"offers": [{"tid": int(i), "price": price + o - 9, "owner": o, "shop": "x", "x": 60.0, "z": 0.0}
                                       for i in str(w[2]).split(",") for o in ((9, 10) if getattr(c, "sold_out", ()) else (9,))]}
                if w[0] == "booth-buy":
                    if w[2] in getattr(c, "sold_out", ()):
                        return {"error": "not on sale at that price, or no money", "money_before": 9000, "sent": False}
                    if c.refusals:
                        c.refusals -= 1
                        return {"sent": True, "money_before": 9000, "money_after": 9000 - c.takes_gold}
                    c.spent.append((w[4], w[6]))
                    c.give(w[4], 1)
                    return {"sent": True}
                return real(*w, **kw)
            c.q.cli = cli
            out.append(c)
        return out

    def test_buys_the_jades_first_and_does_it_before_the_queue(self):
        c, = self.stones(19)
        self.mains(c, until=lambda: 6 in c.finished, limit=900)
        self.assertEqual(c.spent, [(51, 620), (52, 620)])
        self.assertLess(c.finished.index(119), c.finished.index(6))

    def test_no_jade_is_bought_without_room_for_all(self):
        c, = self.stones(19)
        c.bags.update({50 + k: [9000 + k, 1] for k in range(39 - len(c.bags))})
        self.mains(c, until=lambda: 6 in c.finished, limit=900)
        self.assertEqual(c.spent, [])
        self.assertTrue(c.said("no room in the bag"))

    def test_a_refused_deal_is_asked_again_but_not_one_that_was_paid(self):
        c, = self.stones(19)
        c.refusals = 2
        self.mains(c, until=lambda: 119 in c.finished, limit=900)
        self.assertEqual(c.spent, [(51, 620), (52, 620)])
        self.setUp()
        c, = self.stones(19)
        c.refusals, c.takes_gold = 1, 620
        self.mains(c, until=lambda: 6 in c.finished, limit=900)
        self.assertEqual(c.spent, [])

    def test_a_shop_that_sold_out_is_left_for_the_next(self):
        c, = self.stones(19)
        c.sold_out = [9]
        self.mains(c, until=lambda: 119 in c.finished, limit=900)
        self.assertEqual(c.spent, [(51, 621), (52, 621)])
        self.assertFalse(c.said("LATER"))

    def test_the_wait_of_its_last_step_is_spent_on_another_quest(self):
        c, = self.stones(19)
        at = self.w.template(2019) + c.q.off("task_template", "wait_seconds")
        self.w.poke(at, (600).to_bytes(4, "little"))
        asked = []
        ask = c.q.at_npc
        c.q.at_npc = lambda npc, done, *verb, **kw: (asked.append((self.w.clock.now, verb)), ask(npc, done, *verb, **kw))[1]
        self.mains(c, until=lambda: 119 in c.finished, limit=1500)
        self.assertLess(c.finished.index(6), c.finished.index(119))
        first = next(t for t, v in asked if v[:2] == ("taskreturn", 1019))
        last = [t for t, v in asked if v[:2] == ("taskreturn", 2019)]
        self.assertEqual(len(last), 1)
        self.assertGreater(last[0] - first, 600)

    def test_never_above_the_gold_it_has(self):
        c, = self.stones(19, price=1800)
        c.gold = 3500
        self.mains(c, until=lambda: 6 in c.finished, limit=900)
        self.assertEqual((c.spent, 119 in c.finished), ([], False))

    def test_once_a_day_and_again_six_levels_on(self):
        today = time.strftime("%Y-%m-%d", time.localtime(self.w.clock.now))
        for level, day, due in ((14, today, False), (13, today, True), (18, "2020-01-01", True)):
            c, = self.stones(19, book={"day": day, "level": level})
            self.assertEqual(c.q.crazy(19, set()), 119 if due else 0)

    def test_a_pair_waits_until_both_are_due_the_same_one(self):
        a, b = self.stones(19, partner=True)
        self.w.pair(3, crazy=0)
        self.assertEqual(a.q.crazy(19, set()), 0)
        self.assertEqual(b.q.crazy(19, set()), 119)
        self.assertEqual(a.q.crazy(19, set()), 119)


class UserOrders(Case):
    """`tcg run`: what the user asks of a runner while it plays."""

    def talks(self, *ids, far=()):
        for t in ids:
            self.w.npc(20 + t, 4000 if t in far else 200, 0)
            self.w.quest(t, GIVER, step(10 * t, 3, 20 + t))

    def ask(self, *chars, what, task=None):
        return [c.q.ORDERS.handle({"type": f"run.{what}", **({"task": task} if task else {})}) for c in chars]

    def when(self, cond, do):
        """`do` once, at the first moment `cond` holds."""
        done = []
        self.w.clock.hooks.append(lambda dt: not done and cond() and done.append(do()))
        return done

    def test_skip_leaves_the_quest_at_once_and_for_good(self):
        self.talks(7, 6, far=(7,))
        c = self.char(args=(7, 6), finished=[19000])
        self.when(lambda: 7 in c.active and c.x > 300, lambda: self.ask(c, what="skip"))
        self.mains(c, until=lambda: 6 in c.finished, limit=600)
        self.assertEqual((len(c.said("SKIPPED 7")), c.said("LATER 7")), (1, []))
        self.assertNotIn(7, c.finished)

    def test_skip_finishes_the_fight_first(self):
        self.talks(7, 6, far=(7,))
        c, foes = self.char(args=(7, 6), finished=[19000]), []

        def order():
            foes.extend(self.attack(c))
            self.ask(c, what="skip")

        self.when(lambda: 7 in c.active and c.x > 300, order)
        self.mains(c, until=lambda: c.said("SKIPPED 7"), limit=600)
        self.assertFalse(foes[0].alive)

    def test_skip_while_the_daemon_searches_for_a_way(self):
        self.talks(7, 6)
        c = self.char(args=(7, 6), finished=[19000], searching=self.w.clock.now + 600)
        t0 = self.when(lambda: len(c.orders("job.start")) > 3, lambda: (self.ask(c, what="skip"), self.w.clock.now)[1])
        self.mains(c, until=lambda: c.said("SKIPPED 7"), limit=300)
        self.assertLess(self.w.clock.now - t0[0], 5)

    def test_skip_of_one_that_waits_in_the_queue(self):
        self.talks(7, 6, 5)
        c = self.char(args=(7, 6, 5), finished=[19000])
        self.when(lambda: 7 in c.active, lambda: self.ask(c, what="skip", task=6))
        self.mains(c, until=lambda: 5 in c.finished, limit=600)
        self.assertEqual(c.finished, [19000, 7, 5])

    def test_later_comes_back_after_half_an_hour_with_its_tries(self):
        self.talks(7, 6, far=(7,))
        c = self.char(args=(7, 6), finished=[19000])
        t0 = self.when(lambda: 7 in c.active and c.x > 300, lambda: (self.ask(c, what="later"), self.w.clock.now)[1])
        self.mains(c, until=lambda: 7 in c.finished, limit=6000)
        self.assertEqual(c.finished, [19000, 6, 7])
        self.assertGreater(self.w.clock.now - t0[0], 1800)
        self.assertEqual((len(c.said("LATER 7")), c.q.ORDERS.tries), (1, {}))

    def test_next_goes_before_the_queue_and_need_not_be_in_it(self):
        self.talks(7, 6, 5)
        c = self.char(args=(7, 6), finished=[19000])
        self.when(lambda: 7 in c.active, lambda: self.ask(c, what="next", task=5))
        self.mains(c, until=lambda: 6 in c.finished, limit=600)
        self.assertEqual(c.finished, [19000, 7, 5, 6])
        self.assertEqual(c.q.ORDERS.first, [])

    def test_next_takes_the_place_of_one_begun(self):
        """On foot what is begun goes first; what the user asks for goes before it."""
        self.talks(7, 6, 5)
        c = self.char(args=(7, 6), finished=[19000])
        c.active[6] = {"at": 0, "killed": {}}
        self.ask(c, what="next", task=5)
        self.mains(c, until=lambda: 7 in c.finished, limit=600)
        self.assertEqual(c.finished, [19000, 5, 6, 7])

    def test_next_takes_back_a_skip(self):
        self.talks(7)
        c = self.char(args=(7, "--suggest", 900), finished=[19000])
        self.ask(c, what="skip", task=7)
        self.when(lambda: c.said("IDLE"), lambda: self.ask(c, what="next", task=7))
        self.mains(c, until=lambda: 7 in c.finished, limit=600)

    def test_pause_between_two_quests_until_resume(self):
        self.talks(7, 6)
        c = self.char(args=(7, 6), finished=[19000])
        self.when(lambda: 7 in c.active, lambda: self.ask(c, what="pause"))
        self.when(lambda: 7 in c.finished and self.w.clock.now > 1_800_000_000 + 1500, lambda: self.ask(c, what="resume"))
        early = []
        self.w.clock.hooks.append(lambda dt: c.q.ORDERS.paused() and 6 in c.active and early.append(1))
        self.mains(c, until=lambda: 6 in c.finished, limit=3000)
        self.assertEqual(early, [])
        self.assertGreater(len(c.said("PAUSED")), 3)  # wb-auto restarts a silent runner after 10 minutes

    def test_hit_while_paused_it_fights_back(self):
        c, foes = self.char(args=(7,), finished=[19000]), []
        self.talks(7)
        self.ask(c, what="pause")
        self.when(lambda: c.said("PAUSED"), lambda: foes.extend(self.attack(c)))
        self.mains(c, until=lambda: foes and not foes[0].alive, limit=300)

    def pair(self, *ids, **kw):
        self.talks(*ids, **kw)
        a, b = self.two("--suggest", 9000)
        a.offered = b.offered = list(ids)
        return a, b

    def test_a_pair_skips_together(self):
        a, b = self.pair(7, 6, far=(7,))
        self.when(lambda: 7 in a.active and 7 in b.active and a.x > 300, lambda: self.ask(a, b, what="skip", task=7))
        self.mains(a, b, until=lambda: 6 in a.finished and 6 in b.finished, limit=900)
        self.assertLess(max(self.waits(a) + self.waits(b) + [0]), 60)

    def test_a_pair_puts_off_together_when_one_hears_it_later(self):
        a, b = self.pair(7, 6, far=(7,))
        both = lambda: 7 in a.active and 7 in b.active and a.x > 300
        t0 = self.when(both, lambda: (self.ask(a, what="later", task=7), self.w.clock.now)[1])
        self.when(lambda: t0 and self.w.clock.now > t0[0] + 8, lambda: self.ask(b, what="later", task=7))
        self.mains(a, b, until=lambda: 6 in a.finished and 6 in b.finished, limit=900)
        self.assertLess(max(self.waits(a) + self.waits(b) + [0]), 60)

    def test_a_pair_takes_the_next_one_together(self):
        a, b = self.pair(7, 6, 5)
        self.when(lambda: 7 in a.active and 7 in b.active, lambda: self.ask(a, b, what="next", task=5))
        self.mains(a, b, until=lambda: 6 in a.finished and 6 in b.finished, limit=900)
        self.assertEqual((a.finished, b.finished), ([19000, 7, 5, 6], [19000, 7, 5, 6]))

    def test_wrong_orders_are_refused(self):
        c = self.char()
        for order in ({"type": "run.skip"}, {"type": "run.next"}, {"type": "run.dance"}, {"type": "run.next", "task": "7"}, {"type": "run.skip", "task": True}):
            self.assertIn("error", c.q.ORDERS.handle(order))
        c.q.ORDERS.explain = lambda t: {"finished": True}
        self.assertIn("finished", self.ask(c, what="next", task=7)[0]["error"])
        self.assertEqual((c.q.ORDERS.tries, c.q.ORDERS.first), ({}, []))

    def test_over_the_real_socket(self):
        c = self.char()
        orders = c.q.ORDERS
        orders.sock.touch()  # left by a runner that was killed
        threading.Thread(target=orders.serve, daemon=True).start()
        s = socket.socket(socket.AF_UNIX)
        self.addCleanup(s.close)
        s.settimeout(5)
        for _ in range(200):
            try:
                s.connect(str(orders.sock))
                break
            except OSError:
                time.sleep(0.01)
        with s.makefile("rw") as f:
            for line, want in (('{"type":"run.status"}', "run.status"), ("not json", "error"), ('{"type":"run.pause"}', "run.status")):
                f.write(line + "\n")
                f.flush()
                self.assertEqual(json.loads(f.readline())["type"], want)
        self.assertTrue(orders.paused())
        self.assertEqual(orders.sock.stat().st_mode & 0o777, 0o600)


MUTANTS = (  # what breaks, where in the source, by what, the test that must fail
    ("the climb is forgotten", "CLIMB_S * climb", "0", Wings, "test_the_climb_counts"),
    ("the nearest NPC, whatever the stones", "p = easiest(SPAWNS[tid])", "pass", Wings, "test_hands_in_to_the_npc_beside_a_waypoint"),
    ("HP not told yet is dead", 'if u32(obj + off("npc", "max_hp")) else UNKNOWN_HP', "", Wings, "test_a_monster_never_selected_is_alive"),
    ("landed only below 2 m", 's["motion"]["env"] == 0 or s["position"][1] < s["motion"]["ground"] + 2', 's["position"][1] < s["motion"]["ground"] + 2', Land, "test_on_top_of_an_npc_it_has_landed"),
    ("a boss is a target", 'raise Skip(f"the target is a boss {sorted(STRONG & set(left))}")', "pass", NoWay, "test_a_boss_is_no_target_and_no_neighbour"),
    ("the second does not wait for the ground", "until = time.time() + 6\n", "until = 0\n", NoWay, "test_the_second_account_waits_for_the_choice_of_the_first"),
    ("hunts beside a boss", " or boss_near(p)", "", NoWay, "test_a_boss_is_no_target_and_no_neighbour"),
    ("stands to fight a boss", "    if too_strong(on_us()):", "    if False:", ClearFoes, "test_a_boss_that_follows_is_not_fought"),
    ("clear_foes hunts the attackers' own kind", "here=True, monsters=NOTHING)", "here=True, monsters=sorted(foes))", ClearFoes, "test_kills_the_attacker_and_leaves_its_quiet_kin"),
    ("the same, in the whole quest", "here=True, monsters=NOTHING)", "here=True, monsters=sorted(foes))", Together, "test_count_done_quiet_kin_near_stone_wanted_partner_at_the_npc"),
    ("a stone must save 300 m", "STONE_SAVES = 150", "STONE_SAVES = 300", Stone, "test_only_when_it_saves_150_m"),
    ("all the stones are spent", "have <= (0 if stuck else STONES_KEPT)", "have <= 0", Stone, "test_ten_are_kept"),
    ("no fight when the stone is refused", "clear_foes(20)", "pass", Stone, "test_refused_in_combat_clears_the_foes_and_tries_again"),
    ("a wait for the partner is a stall", 'phase == "wait" or ', "", Stall, "test_not_while_waiting_for_the_partner"),
    ("HOLD is ignored", "time.time() < HOLD[0] or ", "", Stall, "test_not_while_it_stands_on_purpose"),
    ("a stall is only logged", "raise Skip(why)", "pass", Stall, "test_fires_after_90_s_of_nothing"),
    ("a refused quest is tried again", "2 if isinstance(e, Refused) else ", "", Npc, "test_a_refused_quest_is_asked_twice_and_never_again"),
    ("hand-ins are refused too", 'verb[0] == "taskaccept" and asked >= 2', "attempt", Npc, "test_a_hand_in_has_four_attempts"),
    ("repeatable quests must be finished", "if not again and not wait(done, 15)", "if not wait(done, 15)", Play, "test_a_repeatable_quest_is_done_once_handed_in"),
    ("timed quests are offered", 'or not timed(t["task"])', "or True", Play, "test_timed_quests_are_offered_only_when_begun"),
    ("a dead partner is waited for", "now - dead > 300", "now - dead > 3000", Partner, "test_five_minutes_dead_or_fifteen_in_all"),
    ("a partner that gave up is waited for", 'root not in h["open"]', "False", Partner, "test_no_use_waiting"),
    ("no help with the partner's count", 'if near and why and h.get("quest")', 'if False and h.get("quest")', Partner, "test_helps_with_the_partner_s_monsters"),
    ("the wrong race's plant", "PLANTS = {1935: 6768, 1936: 6769", "PLANTS = {1935: 6768, 1936: 6768", Collect, "test_only_the_own_race_s_plant_on_foot_and_to_the_end"),
    ("no wings to a teleporter", 'if again or job.get("reason") != "blocked"', 'if True or job.get("reason") != "blocked"', Stone, "test_flies_to_a_teleporter_with_no_way_on_foot"),
    ("stays on the roof", "> 4 and stone(n[1:], stuck=True)", "> 4 and False", Play, "test_a_stone_down_from_the_roof_over_an_npc"),
    ("stands still in the place", "go((goal[0] + dx, goal[1] + dz), 1.5, seconds=5)", "pass", Play, "test_a_place_step_closes_by_walking_inside_it"),
    ("no closer when refused", "elif MELEE and now - hurt > 6", "elif False and now - hurt > 6", Play, "test_a_wb_whose_blows_are_refused_goes_onto_its_target"),
    ("into the canal by the teleporter", "if near and hover_in(near[0]):", "if False:", Play, "test_hovers_down_to_a_teleporter_with_no_way_on_foot"),
    ("two rounds at the one plant", "max(2, 8 // max(len(places), 1))", "2", Play, "test_gathers_three_items_from_the_one_plant"),
    ("on foot among the killers", "if a.walk and wings() and among_killers(p, here(state())):", "if False:", Play, "test_a_wb_flies_over_the_killers_of_arcadia"),
    ("down onto the roof", "if not h or h[0] < y + 2:", "if True:", Play, "test_a_wb_goes_down_a_gap_in_the_roof"),
    ("off at half HP", 'if v["hp"] >= v["max_hp"] * share:', "if True:", Play, "test_breathes_after_a_fight_before_the_trip"),
    ("into the crowd", "+ 40 * crowd[n[0]]", "", Play, "test_a_wb_picks_the_lone_flying_target"),
    ("two at once", "MELEE and len(near) > 1", "MELEE and len(near) > 9", Play, "test_a_wb_leaves_two_in_the_air_early"),
    ("no blow between the skills", "            elif MELEE:", "            elif False:", Play, "test_a_wb_fights_beside_its_target_in_the_air"),
    ("wings under water", '        payload("hold", 8)\n', '        pass\n', Play, "test_rises_to_the_surface_before_the_wings"),
    ("magic defence is not seen", "0x208 + 8 * k)[0] for k in range(5))", "0x208 + 8 * k)[0] * 0 for k in range(5))", Gear, "test_magic_defence_counts_for_pendants_and_belts"),
    ("gathers under fire", "if clear_foes() and math.dist((x, z), here(state())) > 3:", "if False:", Collect, "test_no_gathering_under_attack"),
    ("the gather is left after 25 s", "bag(item) > had or hit(s), 45)", "bag(item) > had or hit(s), 25)", Collect, "test_only_the_own_race_s_plant_on_foot_and_to_the_end"),
    ("one round over the places", "for q in places * max(2, 8 // max(len(places), 1)):", "for q in places:", Collect, "test_a_second_round"),
    ("an order to leave waits for the end", 'if ORDERS.leave and not', "if False and not", UserOrders, "test_skip_leaves_the_quest_at_once_and_for_good"),
    ("round the NPC before asking it", "(4.5 if asked else TALK_M)", "4.5", Npc, "test_talks_from_the_first_place_it_touches"),
    ("the Daemon's ladder within talking range", "math.dist(p, q) <= TALK_M and time.time() - closer > 2", "False", Npc, "test_talks_from_the_first_place_it_touches"),
    ("a giver in the sky is walked to", 'giver.get("way") == "unreachable"', 'giver.get("way") == "x"', Play, "test_a_giver_on_an_island_in_the_sky_is_not_walked_to"),
    ("the WBs fly everywhere", "return up != bool(aloft(p)) and wings()", "return wings()", Play, "test_flies_only_to_an_island_in_the_sky_and_down_from_it"),
    ("goes on by land while in the air", 'if a.walk and state()["motion"]["env"] == 2:', "if False:", Play, "test_a_flight_of_auto_quest_is_landed_before_going_on"),
    ("a hunt flies too", "patience >= 40 and", "", Play, "test_flies_where_no_way_by_land_is_found"),
    ("under the island counts as on it", 'abs(s["position"][1] - GROUND[island]) < 40', "True", Play, "test_flies_only_to_an_island_in_the_sky_and_down_from_it"),
    ("orders wait for the search", "state()  # a stop, an order or a stall meanwhile", "pass", UserOrders, "test_skip_while_the_daemon_searches_for_a_way"),
    ("the last stones on short trips", "if bag(STONE) >= FEW_STONES else 600", "", Stone, "test_few_stones_are_kept_for_long_trips"),
    ("jades it cannot pay", "if cost > gold:", "if False:", CrazyStone, "test_never_above_the_gold_it_has"),
    ("teleporters at any price", 'what["fee"] > NPC_FEE or', "", Stone, "test_a_dear_or_a_far_teleporter_is_for_when_the_stones_are_gone"),
    ("the stone is asked for every level", 'level < last["level"] + 6', "False", CrazyStone, "test_once_a_day_and_again_six_levels_on"),
    ("later uses up a try", "if not isinstance(e, PutOff):", "if True:", UserOrders, "test_later_comes_back_after_half_an_hour_with_its_tries"),
    ("next is only added to the queue", "x[0] not in ORDERS.first, ", "", UserOrders, "test_next_takes_the_place_of_one_begun"),
    ("a pause is silent", "time.time() - told > 300", "not told", UserOrders, "test_pause_between_two_quests_until_resume"),
    ("a place given up is never tried again", "a.partner and not old and given_up(p)", "a.partner and given_up(p)", Partner, "test_a_place_the_partner_gave_up_before_is_tried_again"),
    ("a sold out shop was paid", 'if got.get("sent") is False and got.get("error"):', "if False:", CrazyStone, "test_a_shop_that_sold_out_is_left_for_the_next"),
    ("two wait beside each other", " or (live if math.dist(mate, at) < 40 else [])", "", Play, "test_two_together_go_to_a_monster_far_from_both"),
    ("a patrol goes on for ever", "== 1 and now - kill_at < 45", "== 1", Play, "test_a_patrol_that_finds_nothing_is_not_left_alone_for_ever"),
    ("hunts for any quest", "[FOCUS[0]] if on and FOCUS[0] else []", "[]", Play, "test_auto_quest_hunts_only_for_the_quest_of_the_hunt"),
    ("boxes with a full bag", '["free"] < 6', '["free"] < 1', Boxes, "test_needs_six_free_slots"),
    ("the rest to STR", 'payload("points", vit, 0, st, ag)', 'payload("points", 0, 0, st + vit, ag)', Gear, "test_points_to_what_the_gear_needs_and_the_rest_vit"),
)


class Mutants(unittest.TestCase):
    def test_every_one_is_caught(self):
        good = sim.SOURCE[0]
        self.addCleanup(sim.SOURCE.__setitem__, 0, good)
        for name, old, new, case, test in MUTANTS:
            with self.subTest(name):
                self.assertIn(old, good, "the rule was rewritten: update this mutant")
                sim.SOURCE[0] = good.replace(old, new)
                r = unittest.TestResult()
                case(test).run(r)
                self.assertTrue(r.failures or r.errors, "not noticed")


if __name__ == "__main__":
    unittest.main(warnings="ignore")
