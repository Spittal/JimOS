# The frame after a screen stops moving (docs/modules.md, "Your screen"): a module's page is drawn every frame while
# its `animating` says so, and once more when it stops saying so, so the page shows what the module came to rest at,
# not the last frame it was still moving in. Without that frame a meter stayed above zero in silence and a transport
# that stopped by itself still read "play", until a key was pressed.
# The test synth's picture is bright while a voice sounds and dim at rest. Golden: golden/last-frame-rest.png, looked at.

boot seed tests                             # the core's test modules (tests/modules)
press synth
expect screen golden/last-frame-rest.png    # at rest: the wave dim

down c4                                     # a note: the wave bright, a frame every 33 ms
wait 300ms
up c4
wait 8s                                     # its release over: nothing moves, no key pressed
expect audio silent
expect screen golden/last-frame-rest.png    # the page as at rest
