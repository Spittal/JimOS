boot seed bundled   # TODO: among the bundled set still
# E359: the master's two snapshots, M1 and M2 (the owner, 2026-12-10): on the mixer's page, the mixer key again flips
# the master's effects (and modulators) between them. The first flip starts M2 as a copy of M1.

press mixer
expect ui bar.crumbs == master / mixer
press mixer                       # again: M2, a copy of M1 (no effects)
expect ui bar.status == master M2
down shift                        # M2's effects: add a drive
press t3
up shift
expect ui left.0 == add new effect
press enc4
expect ui right.selected == drive
press enc4
expect ui bar.crumbs == master / 1/1 drive
press t1
press mixer                       # back to M1: no effects
expect ui bar.status == master M1
down shift
press t3
up shift
expect ui left.0 == add new effect
press t1
press mixer                       # M2 again: its drive
expect ui bar.status == master M2
down shift
press t3
up shift
expect ui row.0 == drive
expect screen golden/master-m2.png
press t1
press t3                          # from the effects' page the mixer key goes back to the mixer, no flip
press mixer
expect ui bar.crumbs == master / mixer
expect ui bar.status == master M2
