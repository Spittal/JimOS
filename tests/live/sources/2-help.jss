# Part 2 (tests/live/sources/run.sh): system/sources names jimos.biz for test.tone's file, and for test.hit a file that
# isn't the one there (another CRC): that line is passed over, and the seed record speaks for it.
press synth
down help
wait 100ms                   # drawn once: its length known, so orange can scroll it
turn enc4 9
wait 100ms
expect ui hint.5 == version 1.0.0, from jimos.biz
up help
press drum                   # its help fits: no scrolling
down help
wait 100ms
expect ui hint.3 == version 1.0.0, bundled with JimOS
up help
