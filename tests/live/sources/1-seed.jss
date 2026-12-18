# Where an installed module came from (issue #104), part 1 of 2 (tests/live/sources/run.sh): the seed rules write the
# test modules and their record; nothing says where they came from yet, so a help says they are the bundled set's.
press synth
down help
wait 100ms                   # drawn once: its length known, so orange can scroll it
turn enc4 9
wait 100ms
expect ui hint.5 == version 1.0.0, bundled with JimOS
up help
