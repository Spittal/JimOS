boot seed bundled   # TODO: among the bundled set still
# Belt's own screen (docs/drawing.md; the mockup with the engine's parameters): a conveyor, the sample's waveform
# inside it, packages (grains) dropping from a chute. Blue the read head and the stretch it reads (shift: the grain's
# window), green the packages and the stretch's far end (shift: scattered, tumbling), white the belt and the curtain
# over its end (the cutoff), orange the packages ringing as they land (the resonance). The belt moves with the sound.
# Run: jimos test. Goldens: golden/belt-*.png, looked at before committing.

store put data/chord.wav samples/chord.wav
instrument synth belt samples/chord.wav
press synth
wait 300ms
expect ui bar.crumbs == synth / belt
expect ui belt.sample == loaded
expect screen golden/belt-start.png         # still: no packages, the waveform, the head at the start

turn enc1 30                                # position: the head moves along the sample
turn enc3 -18                               # cutoff: the curtain comes down
turn enc4 32                                # resonance: landings ring
down shift
turn enc1 -25                               # shape: short bursts
turn enc2 30                                # variation: packages scattered, tumbling
up shift
down c4
down g4
wait 900ms
expect audio active
expect screen golden/belt-playing.png
up c4
up g4
wait 3s
expect audio silent
