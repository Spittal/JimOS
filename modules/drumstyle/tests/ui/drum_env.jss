boot seed bundled   # TODO: among the bundled set still
# Drum mode's T2, the dynamic envelope (E163; the OP-1 guide v2.2, 6.4 p.14; docs/plans/drum-envelope.md): its page
# for the drumsynth, the four encoders (attack, middle and release levels, the region), help, and the envelope kept
# when the drum engine changes. Run: jimos test. Goldens: golden/drum-env-*.png, looked at before committing.

store put two_hits.wav samples/two hits.wav      # 0.6 s: two hits, at 0 and 0.3 s
press drum
expect ui bar.crumbs == drum / drumsynth

press t2                                         # the drumsynth takes the envelope: its page
expect ui bar.crumbs == drum / envelope
expect ui drumenv.page == dynamic envelope
expect ui drumenv.attack == 100%                 # flat at first: the drums sound as without it
expect ui drumenv.middle == 100%
expect ui drumenv.release == 100%
expect ui drumenv.region == 33-67%               # the plateau over the middle third, as the guide draws it
expect screen golden/drum-env-flat.png
expect visible

turn enc1 -80                                    # blue: the attack level down
turn enc2 -25                                    # green: the middle a little
turn enc3 -90                                    # white: the release level down
turn enc4 -20                                    # orange: the region earlier
expect ui drumenv.attack == 20%
expect ui drumenv.middle == 75%
expect ui drumenv.release == 10%
expect ui drumenv.region == 20-53%
expect screen golden/drum-env-shaped.png

press f3                                         # the kick, shaped
expect audio active
turn enc4 100                                    # the region at its end: the plateau last
expect ui drumenv.region == 67-100%
down shift                                       # no shift layer: shift + a turn changes nothing
turn enc1 10
up shift
expect ui drumenv.attack == 20%

down help
expect ui help == drum / envelope
expect ui hint.0 == blue turn: attack
expect ui hint.3 == orange turn: region
up help

press t1                                         # back to the engine's page; T2 again shows the envelope as it was
expect ui bar.crumbs == drum / drumsynth
instrument drum drumsampler samples/two hits.wav # another drum engine: it takes the channel's envelope
expect ui bar.crumbs == drum / drumsampler
press t2
expect ui bar.crumbs == drum / envelope
expect ui drumenv.attack == 20%
expect ui drumenv.region == 67-100%
press f3
expect audio active
