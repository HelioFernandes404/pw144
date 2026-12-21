"""Unit tests for re/ghidra/symbols.py (no Ghidra needed): python3 -I -m unittest discover -s re/tests"""
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "ghidra"))
from symbols import HYPOTHESIS_PREFIX, load, load_file  # noqa: E402

SAMPLE = """
[functions.send_packet]
address   = 0x0093c220
signature = "fastcall(ecx = opcode, edx = buf)"
status    = "confirmed"
[functions.maybe_revive]
address = 0x005cab40
status  = "hypothesis"
[functions.old]
address = 0x1000
status  = "deprecated"
[globals.game]
address = 0x010a7bcc
type    = "CECGame*"
status  = "confirmed"
[structs.host]
vtable = 0xdeaec0
status = "confirmed"
[structs.host.fields]
hp = { offset = 0x10, type = "i32", status = "confirmed" }
[structs.no_vtable]
status = "confirmed"
[constants.object_kind]
status = "confirmed"
npc    = 6
"""


class LoadTest(unittest.TestCase):
    def test_names_kinds_and_order(self):
        got = [(s.kind, s.name, s.address) for s in load(SAMPLE)]
        self.assertEqual(
            got,
            [
                ("function", HYPOTHESIS_PREFIX + "maybe_revive", 0x5CAB40),
                ("function", "send_packet", 0x93C220),
                ("vtable", "vtable_host", 0xDEAEC0),
                ("global", "game", 0x10A7BCC),
            ],
        )

    def test_comment_carries_status_and_signature(self):
        sp = next(s for s in load(SAMPLE) if s.name == "send_packet")
        self.assertIn("symbols.toml: confirmed", sp.comment)
        self.assertIn("signature: fastcall", sp.comment)

    def test_real_file_parses_with_function_addresses_in_image(self):
        syms = load_file(ROOT / "symbols.toml")
        self.assertGreater(len(syms), 20)
        funcs = [s.address for s in syms if s.kind == "function"]
        self.assertTrue(all(0x400000 <= a < 0x2000000 for a in funcs))


if __name__ == "__main__":
    unittest.main()
