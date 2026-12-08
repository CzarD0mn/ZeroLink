import json
import unittest

from zerolink.config import Config, deep_merge, valid_callsign, valid_locator

from .helpers import SandboxTest


class ConfigTests(SandboxTest):
    def test_defaults_and_save_roundtrip(self):
        cfg = Config.load()
        self.assertEqual(cfg.get("ardop.port"), 8515)
        cfg.set("station.callsign", "kd9xyz")
        cfg.save()
        again = Config.load()
        self.assertEqual(again.callsign, "KD9XYZ")
        self.assertEqual(again.get("mercury.port"), 8300)

    def test_old_file_gains_new_keys(self):
        cfg = Config.load()
        cfg.path.parent.mkdir(parents=True, exist_ok=True)
        cfg.path.write_text(json.dumps({"station": {"callsign": "W1AW"}}))
        cfg = Config.load()
        self.assertEqual(cfg.callsign, "W1AW")
        self.assertEqual(cfg.get("station.locator"), "")
        self.assertEqual(cfg.get("ax25.agw_port"), 8000)

    def test_corrupt_file_is_set_aside(self):
        path = Config.load().path
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text("{not json")
        cfg = Config.load()
        self.assertEqual(cfg.callsign, "")
        self.assertTrue(path.with_suffix(".json.bad").exists())

    def test_problems(self):
        cfg = Config.load()
        self.assertIn("Callsign not set", cfg.problems())
        cfg.set("station.callsign", "W1AW")
        self.assertEqual(cfg.problems(), [])
        cfg.set("ptt.method", "rigctld")
        self.assertTrue(any("rigctld" in p for p in cfg.problems()))


class Validation(unittest.TestCase):
    def test_callsigns(self):
        for ok in ("W1AW", "KD9XYZ", "N0CALL-10", "VE3ABC", "2E0XYZ", "DB0DFR"):
            self.assertTrue(valid_callsign(ok), ok)
        for bad in ("", "HELLO", "W1AW-16", "W1 AW"):
            self.assertFalse(valid_callsign(bad), bad)

    def test_locators(self):
        for ok in ("", "FN31", "fn31pr", "EM12ab34"):
            self.assertTrue(valid_locator(ok), ok)
        self.assertFalse(valid_locator("ZZ99"))

    def test_deep_merge_does_not_mutate(self):
        base = {"a": {"b": 1}}
        out = deep_merge(base, {"a": {"c": 2}})
        self.assertEqual(out, {"a": {"b": 1, "c": 2}})
        self.assertEqual(base, {"a": {"b": 1}})
