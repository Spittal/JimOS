# The storage service (ADR 0020, section 2; E270): a module's own folder on the unit's storage, data/<its id>/, given
# to a file whose manifest declares "storage" (E276: declared is given; no grant). The module here is keep
# (modules/keep): a level with a trim it remembers in its file data/org.jimos.keep/trim. It is no part of the default
# set: pushed, it runs isolated, and its requests leave its calls in the call's queue; the core carries them out after
# the call, into the module's own folder only.
# - The trim is saved two seconds after the last turn, and a fresh copy of the module (unloaded and loaded again: all
#   a restart leaves it is its file) reads it back.
# - The file is the owner's to see and change (disk mode, `jimos ls data/org.jimos.keep`): a line of text.
# A module that doesn't declare "storage" has a null service, and a request forged into its queue is refused:
# tests/test_services.c. Run: jimos test.

wait 700ms
down synth
up synth

# ---- declared, so given: its own folder ----
module load build:jmod/org.jimos.keep.jmod
wait 200ms
expect log module: loaded org.jimos.keep (sim), isolated
expect no log not given
down shift
press t3
up shift
press enc4
turn enc4 11
expect ui right.selected == keep
press enc4
wait 200ms
expect ui bar.crumbs == synth / 1/1 keep
expect log org.jimos.keep: no trim kept yet  # it asked for its file: there is none
expect ui block.enc4 == 100
turn enc4 -30
expect ui block.enc4 == 70
wait 1s
expect no store data/org.jimos.keep/trim    # still settling
wait 2s
expect store data/org.jimos.keep/trim
expect log org.jimos.keep: the trim saved

# ---- a restart: all that is left of it is its file ----
module unload org.jimos.keep
wait 200ms
module load build:jmod/org.jimos.keep.jmod
wait 200ms
down shift
press t3
up shift
press enc4
turn enc4 11
expect ui right.selected == keep
press enc4
wait 200ms
expect ui bar.crumbs == synth / 1/1 keep
expect log org.jimos.keep: the trim read from its file
expect ui block.enc4 == 70
down c4
wait 200ms
expect audio active                         # and it is an effect like any other
up c4

# ---- the owner's own change to the file (as in disk mode) is what it reads next ----
module unload org.jimos.keep
wait 200ms
store put data/keep_trim_42.txt data/org.jimos.keep/trim
module load build:jmod/org.jimos.keep.jmod
wait 200ms
down shift
press t3
up shift
press enc4
turn enc4 11
press enc4
wait 200ms
expect ui block.enc4 == 42
