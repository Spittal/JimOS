# Module files (ADR 0018): a module added while the OS runs replaces the one of its id in place, at the next block,
# its places keeping their values and state; unloaded, the modules folder's version comes back. Here the module is
# chef built as a host library (modules/chef.so beside jimos-sim), pushed into RAM over the chef the folder holds.
# Run: jimos test. Golden: golden/module-file.png, looked at before committing.

down synth                                  # the OS starts on tape (the owner, 2026-12-09): this session's synth page
up synth
down shift
press t3
up shift
press enc4                                  # into the effects to add
turn enc4 8
expect ui right.selected == chef
press enc4                                  # add it: its page
expect ui bar.crumbs == synth / 1/1 chef
turn enc1 40                                # the low band hotter, so the values kept show
expect ui block.enc1 == +29db

# The library replaces the folder's chef where it is: the same page, the same values
module load chef
wait 100ms
expect log replaced org.jimos.chef
expect ui bar.crumbs == synth / 1/1 chef
expect ui block.enc1 == +29db
expect ui block.enc4 == +4db

# It plays: a chord through it, its pans sizzling
down c4
down e4
down g4
wait 1s
expect audio active
expect ui chef.low != 0
expect screen golden/module-file.png
up c4
up e4
up g4

# Loaded again (a new build pushed): replaced again, nothing lost
module load chef
wait 100ms
expect ui block.enc1 == +29db

# Unloaded: the folder's chef back in its place
module unload org.jimos.chef
wait 100ms
expect log unloaded org.jimos.chef: its file's version back
expect ui bar.crumbs == synth / 1/1 chef
expect ui block.enc1 == +29db

# A library that isn't there: said, and nothing changes
module load nothing
expect log module load: can't read the library
expect ui bar.crumbs == synth / 1/1 chef
