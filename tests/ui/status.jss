# The power, time and input services (ADR 0020, E244-E246), through the status utility (modules/status: the services'
# example, not in the default set; pushed here as the developer's `push --privileged` would, a utility being
# privileged-only). Each row is one service's state: the page reads, the core keeps the states current, and a change
# is on screen at the next frame with nothing asked.
# The simulator's battery is the "battery" command's; its clock counts from 2010-01-01, never set, until "clock".

wait 700ms
module load build:jmod/org.jimos.status.jmod privileged
wait 100ms
expect log module: loaded org.jimos.status (sim), privileged
down shift
press help
up shift
turn enc4 4
press enc4
expect ui bar.crumbs == settings / utilities
turn enc4 5
expect ui list.selected == status
press enc4
wait 400ms
expect ui bar.crumbs == utilities / status

# the time: the clock never set (it counts from its reset), the time since start
expect ui status.time == 00:00:01  fri 2010-01-01  not set
expect ui status.up == 0:00:01
wait 2s
expect ui status.time == 00:00:03  fri 2010-01-01  not set     # the seconds move: the page animates
expect ui status.up == 0:00:03

# set (the platform's, as the owner would with another tool: JimOS doesn't set it yet)
clock 2026-12-09 23:59:58
wait 400ms
expect ui status.time == 23:59:58  wed 2026-12-09
wait 3s
expect ui status.time == 00:00:01  thu 2026-12-10              # midnight: the date and the weekday follow

# the battery: not known until the platform reads it, then as it reads
expect ui status.battery == not known yet
battery 62
wait 1100ms
expect ui status.battery == 62 %
battery 62 charging
wait 1100ms
expect ui status.battery == 62 %  charging
expect ui bar.battery == 62%+                                  # the bottom bar's, from the same signals

# the input (E246): which of the platform's inputs, the gain the platform gave, heard or not, a cable in the jack, and
# the level the core measures on the input channel (monitored or not)
expect ui status.input == mic  0 dB  not heard
expect ui status.input_level == silent
input wav two_hits.wav                                         # two hits, each peaking at -8.8 dB and dying away
wait 40ms
expect ui status.input_level == -12 dB                         # to the 6 dB below
wait 200ms
expect ui status.input_level == -24 dB                         # falling with it
wait 3s
expect ui status.input_level == silent
jack in                                                        # a cable: the line in becomes the input
wait 200ms
expect ui status.input == line in  0 dB  not heard  cable
jack
wait 200ms
expect ui status.input == mic  0 dB  not heard

# a platform without a clock: the year 0 ("no clock"), the time since start still counted
clock none
wait 400ms
expect ui status.time == no clock
expect ui status.up == 0:00:13
