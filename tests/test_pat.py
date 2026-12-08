import json
import unittest

from zerolink import pat
from zerolink.config import Config

from .helpers import FIXTURES, SandboxTest


def cfg(**over):
    c = Config({"station": {"callsign": "KD9XYZ", "locator": "en52"}})
    for k, v in over.items():
        c.set(k.replace("__", "."), v)
    return c


class ApplySettings(unittest.TestCase):
    def setUp(self):
        self.default = json.loads((FIXTURES / "pat-1.1.0-default-config.json").read_text())

    def test_basic_sync(self):
        out = pat.apply_settings(self.default, cfg())
        self.assertEqual(out["mycall"], "KD9XYZ")
        self.assertEqual(out["locator"], "EN52")
        self.assertEqual(out["ardop"]["addr"], "localhost:8515")
        self.assertEqual(out["ardop"]["arq_bandwidth"]["Max"], 500)
        self.assertEqual(out["varahf"]["addr"], "localhost:8300")  # Mercury
        self.assertEqual(out["ax25"]["engine"], "agwpe")
        self.assertEqual(out["agwpe"]["addr"], "localhost:8000")
        self.assertNotIn(pat.RIG_NAME, out["hamlib_rigs"])
        self.assertFalse(out["ardop"]["ptt_ctrl"])
        # unrelated Pat settings survive
        self.assertEqual(out["connect_aliases"], self.default["connect_aliases"])
        self.assertEqual(self.default["mycall"], "")  # input not mutated

    def test_rigctld_ptt(self):
        c = cfg(rig__enabled=True, ptt__method="rigctld", rig__port=4533)
        out = pat.apply_settings(self.default, c)
        self.assertEqual(out["hamlib_rigs"][pat.RIG_NAME],
                         {"address": "localhost:4533", "network": "tcp"})
        self.assertTrue(out["ardop"]["ptt_ctrl"])
        self.assertEqual(out["ardop"]["rig"], pat.RIG_NAME)
        self.assertFalse(out["varahf"]["ptt_ctrl"])  # Mercury keys via Hamlib itself
        # turning the rig off removes it again
        c.set("rig.enabled", False)
        self.assertNotIn(pat.RIG_NAME, pat.apply_settings(out, c)["hamlib_rigs"])


class Urls(unittest.TestCase):
    def test_connect_urls(self):
        c = cfg()
        self.assertEqual(pat.connect_url("ardop", "w1aw-10", c), "ardop:///W1AW-10?bw=500MAX")
        self.assertEqual(pat.connect_url("mercury", "DB0DFR", c, freq="7050.3"),
                         "varahf:///DB0DFR?bw=2300")  # no rig: freq dropped
        self.assertEqual(pat.connect_url("ax25", "K1ABC-10", c), "ax25+agwpe:///K1ABC-10")
        self.assertEqual(pat.connect_url("telnet", "", c), "telnet")
        c.set("rig.enabled", True)
        self.assertEqual(pat.connect_url("mercury", "DB0DFR", c, freq="7050.3"),
                         "varahf:///DB0DFR?bw=2300&freq=7050.3")

    def test_parse_rmslist(self):
        gws = pat.parse_rmslist((FIXTURES / "rmslist.txt").read_text())
        self.assertEqual([g.callsign for g in gws], ["DB0DFR", "DM6TS-10", "8P6BWS", "4F1PUZ-10"])
        self.assertEqual(gws[0].dial, "7050.3")
        self.assertEqual(gws[0].mode, "Mercury")
        self.assertEqual(gws[1].mode, "Mercury 500")
        self.assertEqual(gws[3].dial, "145220.0")
        self.assertEqual(pat.url_freq(gws[2].url), "7090.5")
        self.assertTrue(gws[0].label(40).startswith("DB0DFR"))

    def test_prompt_regex(self):
        self.assertTrue(pat.ACCOUNT_PROMPT_RE.search("Answer [c(ontinue), a(bort)]: "))

    def test_split_addresses(self):
        self.assertEqual(pat.split_addresses("W1AW, a@b.org;K1ABC  "), ["W1AW", "a@b.org", "K1ABC"])


class PatFiles(SandboxTest):
    def test_password_roundtrip_and_permissions(self):
        pat.save_pat_config({"mycall": "X"})
        pat.set_password("s3cret")
        self.assertEqual(pat.get_password(), "s3cret")
        mode = pat.paths.pat_config_file().stat().st_mode & 0o777
        self.assertEqual(mode, 0o600)
