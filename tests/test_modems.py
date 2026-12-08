import unittest

from zerolink import modems, system
from zerolink.config import Config

from .helpers import FIXTURES, SandboxTest


def cfg(method="vox", **over):
    c = Config({"station": {"callsign": "KD9XYZ"}})
    c.set("ptt.method", method)
    for k, v in over.items():
        c.set(k.replace("__", "."), v)
    return c


class Argv(SandboxTest):
    def test_ardop(self):
        argv = modems.ardop_argv(cfg())
        self.assertEqual(argv[-3:], ["8515", "plughw:1,0", "plughw:1,0"])
        self.assertNotIn("-p", argv)
        self.assertIn("-p", modems.ardop_argv(cfg("rts")))
        a = modems.ardop_argv(cfg("gpio", ptt__gpio_pin=27))
        self.assertEqual(a[a.index("-g") + 1], "27")
        a = modems.ardop_argv(cfg(ardop__extra_args='-H "DRIVELEVEL 90"'))
        self.assertIn("DRIVELEVEL 90", a)
        self.assertLess(a.index("-H"), a.index("8515"))  # options before positionals

    def test_mercury(self):
        argv = modems.mercury_argv(cfg())
        self.assertEqual(argv[:2], ["mercury", "-C"])
        for flag, val in (("-x", "alsa"), ("-p", "8300"), ("-b", "8100"), ("-i", "plughw:1,0")):
            self.assertEqual(argv[argv.index(flag) + 1], val)

    def test_mercury_ini_ptt(self):
        self.assertIn("method = none", modems.mercury_ini(cfg()))
        ini = modems.mercury_ini(cfg("dtr", ptt__device="/dev/ttyUSB1"))
        self.assertIn("method = serial", ini)
        self.assertIn("device = /dev/ttyUSB1", ini)
        self.assertIn("line = dtr", ini)
        self.assertIn("cm108_gpio = 3", modems.mercury_ini(cfg("cm108")))
        self.assertIn("gpio_line = 17", modems.mercury_ini(cfg("gpio")))
        ini = modems.mercury_ini(cfg("rigctld", rig__enabled=True))
        self.assertIn("hamlib_model = 2", ini)
        self.assertIn("device = 127.0.0.1:4532", ini)

    def test_direwolf_conf(self):
        conf = modems.direwolf_conf(cfg("rts"))
        self.assertIn("MYCALL KD9XYZ", conf)
        self.assertIn("PTT /dev/ttyUSB0 RTS", conf)
        self.assertIn("AGWPORT 8000", conf)
        self.assertIn("MODEM 1200", conf)
        self.assertNotIn("PTT", modems.direwolf_conf(cfg("vox")))
        self.assertIn("PTT CM108 /dev/hidraw0", modems.direwolf_conf(cfg("cm108", ptt__device="/dev/hidraw0")))
        self.assertIn("PTT RIG 2 localhost:4532", modems.direwolf_conf(cfg("rigctld")))

    def test_rigctld(self):
        self.assertEqual(modems.rigctld_argv(cfg()), ["rigctld", "-m", "1", "-t", "4532"])
        a = modems.rigctld_argv(cfg(rig__model=3073, rig__baud=19200))
        self.assertEqual(a[a.index("-r") + 1], "/dev/ttyUSB0")
        self.assertEqual(a[a.index("-s") + 1], "19200")


class ServiceLifecycle(SandboxTest):
    def test_start_stop_with_fake_binary(self):
        """Run a stand-in 'rigctld' that listens on the configured port."""
        import os
        import sys
        bindir = self.root / "bin"
        bindir.mkdir()
        fake = bindir / "rigctld"
        fake.write_text(
            f"#!{sys.executable}\n"
            "import socket, sys, time\n"
            "port = int(sys.argv[sys.argv.index('-t') + 1])\n"
            "s = socket.socket(); s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)\n"
            "s.bind(('127.0.0.1', port)); s.listen(1)\n"
            "time.sleep(20)\n")
        fake.chmod(0o755)
        old_path = os.environ["PATH"]
        os.environ["PATH"] = f"{bindir}:{old_path}"
        try:
            import socket
            with socket.socket() as probe:
                probe.bind(("127.0.0.1", 0))
                free_port = probe.getsockname()[1]
            c = cfg(rig__port=free_port)
            sm = modems.ServiceManager(c)
            self.assertEqual(sm.status("rig"), "stopped")
            ok, msg = sm.start("rig")
            self.assertTrue(ok, msg + "\n" + "\n".join(sm.tail("rig")))
            self.assertTrue(sm.wait_ready("rig", timeout=5))
            self.assertEqual(sm.status("rig"), "ready")
            self.assertTrue(sm.pidfile("rig").exists())
            sm.stop("rig")
            self.assertFalse(sm.running("rig"))
            self.assertFalse(sm.pidfile("rig").exists())
        finally:
            os.environ["PATH"] = old_path


class Devices(unittest.TestCase):
    def test_parse_arecord(self):
        devs = system.parse_aplay_list((FIXTURES / "arecord-l.txt").read_text())
        self.assertEqual([d.alsa for d in devs], ["plughw:0,0", "plughw:1,0"])
        self.assertIn("USB Audio Device", devs[1].name)
