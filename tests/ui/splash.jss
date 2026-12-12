# The start screen (the owner, 2026-12-06: "a fun animation of JimOS logo animating in"; core/os/src/splash.c): up from
# the start until the setup kept across restarts is back, at least the animation's 1.8 s; input ignored meanwhile, so
# nothing plays or changes under the player; then the mode they left (the setup's 'W' record, live.c).
# data/drum_mode.setup: the setup as saved by the power switch after `press drum` with the set "tests" (the
# defaults, in drum mode): `boot seed tests`, `press drum`, `switch off` in a simulator with --store, then its
# live/setup.
boot seed tests                             # the core's test modules (tests/modules)
store put data/drum_mode.setup live/setup
splash
expect ui start == JimOS
wait 300ms
expect screen golden/splash-face.png
wait 400ms
expect screen golden/splash-drop.png
press drum
press f3
expect audio silent
wait 700ms
expect screen golden/splash-sweep.png
expect log setup restored
expect ui start
expect ui start.waiting == no
wait 700ms
expect log start screen down at
expect no ui start
expect screen golden/splash-drum.png
expect visible
