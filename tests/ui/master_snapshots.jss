# E359: the master's two snapshots, M1 and M2 (the owner, 2026-12-10): on the mixer's page, the mixer key again flips
# the master's effects (and modulators) between them. The first flip starts M2 as a copy of M1. The snapshots are the
# core's (live.c, os.c). Run: jimos test. Golden: golden/master-m2.png.
boot seed tests                             # the core's test modules (tests/modules)

press mixer
expect ui bar.crumbs == master / desk
press mixer                       # again: M2, a copy of M1 (no effects)
expect ui bar.status == master M2
down shift                        # M2's effects: add a gain
press t3
up shift
expect ui left.0 == add new effect
press enc4
expect ui right.selected == gain
press enc4
expect ui bar.crumbs == master / 1/1 gain
press t1
press mixer                       # back to M1: no effects
expect ui bar.status == master M1
down shift
press t3
up shift
expect ui left.0 == add new effect
press t1
press mixer                       # M2 again: its gain
expect ui bar.status == master M2
down shift
press t3
up shift
expect ui row.0 == gain
expect screen golden/master-m2.png
press t1
press t3                          # from the effects' page the mixer key goes back to the mixer, no flip
press mixer
expect ui bar.crumbs == master / desk
expect ui bar.status == master M2
