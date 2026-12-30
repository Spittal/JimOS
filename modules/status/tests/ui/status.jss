# The power, time, input and output services (ADR 0020, E244-E247), and the transport, screen and system services
# (E257-E259) on its second page, through the status utility (modules/status: the services' example; isolated as
# every module that doesn't declare otherwise: E288). Each row is one service's
# state: the page reads, the core keeps the states current, and a change is on screen at the next frame with nothing
# asked. Then the power service's USB cable (E277).
# The simulator's battery is the "battery" command's; its clock counts from 2010-01-01, never set, until "clock".

wait 700ms
wait 100ms
expect no log module: loaded org.jimos.status (sim)    # installed from its file, not pushed
down shift
press help
up shift
turn enc4 4
press enc4
expect ui bar.crumbs == settings / utilities
expect ui list.selected == status          # the only utility here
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
expect ui status.battery == 62 %  charging  usb: power         # a platform that can't read the cable: charging says it
expect ui bar.battery == 62%                                   # the bottom bar's, from the same signals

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
jack in                                                        # a cable: the input stays the mic (E281), "cable" says it
wait 200ms
expect ui status.input == mic  0 dB  not heard  cable
jack
wait 200ms
expect ui status.input == mic  0 dB  not heard

# the output (E247): the speaker, a cable in the output jack, the volume knob where the platform reads one, what a
# computer hears over USB, the master's level, the audio path's load
expect ui status.output == speaker
expect ui status.output_level == silent
volume 504
wait 200ms
expect ui status.output == speaker  volume 50 %
jack out                                                       # headphones: the speaker off
wait 200ms
expect ui status.output == speaker off  cable  volume 50 %
jack
wait 200ms
expect ui status.output == speaker  volume 50 %
press mic                                                      # the input heard: it reaches the master (mic leaves
down shift                                                     # settings for the input's page, E439: back to status)
press help
up shift
press enc4
press enc4
wait 50ms
input wav two_hits.wav
wait 40ms
expect ui status.input == mic  0 dB  heard
expect ui status.output_level == -18 dB                        # what leaves the core: the hit, falling
expect ui status.input_level == -18 dB                         # the same sound on its way in
press mic                                                      # the input's page, then off
press mic
down shift
press help
up shift
press enc4
press enc4
wait 1s
expect ui status.output_level == silent
expect screen golden/status.png

# a platform without a clock: the year 0 ("no clock"), the time since start still counted
clock none
wait 400ms
expect ui status.time == no clock
expect ui status.up == 0:00:15

# The second page (E257-E259), orange turned: the transport, the screen and the system services.
turn enc4 1
wait 100ms
expect ui status.transport == 120.00 bpm  4/4  stopped
expect ui status.screen == 320x160  safe 0,0,317,147          # the simulator has no refresh to lock to: no rate
expect ui status.jimos == 0.3.3  abi 1
expect ui status.module == org.jimos.status  1.2.1             # its own id and its file's version
expect no ui status.time
expect screen golden/status-system.png
turn enc4 -1                                                   # and back
wait 100ms
expect ui status.time == no clock

# The power service's USB cable (E277): `usb` is power on the cable, read by the platform (on the OP-1 the USB
# controller's reading of the cable's power wire), whatever is at its other end; `computer` is a computer talking on
# it. The simulator's cable is the "usb" command's: power, computer, off, or none (the platform can't tell, as at
# start: the core then goes by the battery's charging alone, as before E277).

# a platform that can't read the cable: charging is all that says so
battery 100
wait 1100ms
expect ui status.battery == 100 %
battery 62 charging
wait 1100ms
expect ui status.battery == 62 %  charging  usb: power

# one that reads it: no cable
usb off
battery 62
wait 1100ms
expect ui status.battery == 62 %

# a wall charger, the battery full: nothing charges and nothing talks, the cable still carries power
battery 100
usb power
wait 1100ms
expect ui status.battery == 100 %  usb: power

# a charger, charging
battery 62 charging
wait 1100ms
expect ui status.battery == 62 %  charging  usb: power

# a computer talking on the cable, charging and then full
usb computer
wait 1100ms
expect ui status.battery == 62 %  charging  usb: computer
expect ui bar.power == charging                                 # the bottom bar's bolt
battery 100
wait 1100ms
expect ui status.battery == 100 %  usb: computer

# the computer asleep (no traffic): power still
usb power
wait 1100ms
expect ui status.battery == 100 %  usb: power

# the cable out while the gauge still says it charges (it is read every few seconds): charging is cable power
battery 62 charging
usb off
wait 1100ms
expect ui status.battery == 62 %  charging  usb: power
battery 62
wait 1100ms
expect ui status.battery == 62 %
