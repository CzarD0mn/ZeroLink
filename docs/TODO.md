# ZeroLink to-do

Planned for future builds. Not started yet.

## Remove VOX as a PTT method

The owner found VOX very unreliable for Winlink connects: with ARDOP and
Mercury's quick turnarounds, the radio's VOX keys late or drops early, and
connects rarely succeed. Take it out of the PTT methods.

- Drop `"vox"` from `PTT_METHODS` / `PTT_HELP` (src/config.c) and pick a new
  default for `ptt.method`. VOX is the default today, so new installs need
  one: probably `rigctld` (CAT) when a radio is chosen, else none until the
  operator picks one.
- Existing settings with `ptt.method = "vox"`: on load, switch them to CAT
  PTT if rig control is on, otherwise show a problem in `cfg_problems`
  (Settings / Connect: "choose a PTT method").
- Generated configs: `mercury.ini` (`method = none`), `direwolf.conf` (no
  `PTT` line) and Pat's `ptt_ctrl` lose their VOX case. Update the tests in
  tests/tests.c (test_cfg uses "vox", test_generated_configs checks it).
- Radio profiles saved with VOX get the same migration when used.
- The SignaLink USB keys the radio with its own audio-triggered circuit
  (docs/HARDWARE.md lists it as `vox`). Without VOX it needs CAT PTT
  (`rigctld`) instead; say so in the docs and the PTT help.
- Docs: README (PTT methods, Audio levels "with VOX that would transmit"),
  docs/HARDWARE.md, the radio notes in src/radios.c that mention VOX.
