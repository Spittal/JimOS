boot seed bundled   # TODO: among the bundled set still
# The clock (E278), a utility in the bundled set: the unit's date and time, large, and set by hand. The encoders are
# the OP-1's own for its clock (the guide's 11.2): blue the month (on into the next year; with shift the year), green
# the day, white the hour, orange the minute. Turning makes a new time that stands still, its seconds at 00, while the
# clock runs on; an orange click sets the clock to it (the time-set service: the core checks it and asks the
# platform); leaving without that click changes nothing.

clock 2029-06-13 09:21:22        # as this project's unit read (E82): set at some time, and wrong
down shift
press help
up shift
turn enc4 4
press enc4
expect ui bar.crumbs == settings / utilities
turn enc4 2
expect ui list.selected == clock
press enc4
wait 400ms
expect ui bar.crumbs == utilities / clock
expect log utilities: open clock
expect ui clock.weekday == wednesday
expect ui clock.date == 2029-06-13
expect ui clock.time == 09:21:22
expect ui clock.state == turn to change the date and the time
expect no ui clock.confirm
expect visible
expect screen golden/clock-open.png
wait 2s
expect ui clock.time == 09:21:24                 # it runs: the page animates

# a new time: it stands still while the clock runs on, and says it is not set yet
turn enc4 9                                      # orange: the minute
expect ui clock.time == 09:30:00                 # the seconds at 00
expect ui clock.confirm == orange click
turn enc3 8                                      # white: the hour
turn enc2 -4                                     # green: the day
turn enc1 6                                      # blue: the month, on into the next year
expect ui clock.date == 2029-12-09
down shift
turn enc1 -3                                     # shift + blue: the year
up shift
expect ui clock.date == 2026-12-09
expect ui clock.time == 17:30:00
expect ui clock.weekday == wednesday
wait 1s
expect ui clock.time == 17:30:00
expect ui clock.state == not set yet: the clock reads 09:21:26
expect visible
expect screen golden/clock-new.png

# help, built as every module's is: the encoders left to right, each one's turn then its click (blue's click is the
# host's: back to the list), then its notes
down help
expect ui help == utilities / clock
expect ui hint.0 == blue turn: month | shift: year
expect ui hint.1 == blue click: back
expect ui hint.2 == green turn: day
expect ui hint.3 == white turn: hour
expect ui hint.4 == orange turn: minute
expect ui hint.5 == orange click: set clock
expect ui hint.6 == the unit's own date and time
expect ui bar.crumbs == utilities / clock
expect ui bar.back == blue
up help

# leaving without the orange click changes nothing
press enc1
expect ui bar.crumbs == settings / utilities
expect log utilities: closed
expect no log time: the clock set
press enc4
wait 400ms
expect ui clock.date == 2029-06-13
expect ui clock.state == turn to change the date and the time

# the months stop at the first and the last the clock can be set to; a short month takes the 31st down
turn enc2 18                                     # the 31st... of a 30-day month: round to the 1st
expect ui clock.date == 2029-06-01
turn enc2 -1
expect ui clock.date == 2029-06-30
turn enc1 -4
expect ui clock.date == 2029-02-28               # February's last
turn enc1 2000
expect ui clock.date == 2098-12-28
turn enc1 -2000
expect ui clock.date == 2011-01-28
press enc1                                       # and that isn't set either
press enc4
wait 400ms
expect ui clock.date == 2029-06-13

# set: an orange click. The core checks it, the main loop asks the platform's clock; the time service follows
turn enc4 9
turn enc3 8
turn enc2 -4
turn enc1 6
down shift
turn enc1 -3
up shift
press enc4
wait 200ms
expect log time: the clock set to 2026-12-09 17:30:00
expect ui clock.date == 2026-12-09
expect ui clock.time == 17:30:00
expect ui clock.state == set
expect no ui clock.confirm
wait 3s
expect ui clock.time == 17:30:03                 # the clock itself, running from the new time
clock show
expect screen golden/clock-set.png
press enc4                                       # nothing turned since: nothing to set
wait 100ms
expect ui clock.state == set

# a clock that was never set says so; `jimos clock set`'s way (the core's own asker) sets it the same
press enc1
clock 2010-01-01 00:00:10                        # where a clock that was never set counts from
press enc4
wait 400ms
expect ui clock.date == 2010-01-01
expect ui clock.state == the clock was never set
clock set 2027-02-28 23:59:58
wait 400ms
expect log time: the clock set to 2027-02-28 23:59:58
expect ui clock.date == 2027-02-28
expect ui clock.state == turn to change the date and the time
wait 2s
expect ui clock.date == 2027-03-01               # over midnight, into March
expect ui clock.weekday == monday
clock set 2027-02-29 12:00:00                    # not a date: refused, the clock as it was
clock set 2010-06-01 12:00:00                    # before the first year: refused
clock set 2099-09-19 00:00:00                    # past the last day the clock counts: refused
wait 400ms
expect ui clock.date == 2027-03-01
expect no log time: the clock set to 2027-02-29
expect no log time: the clock set to 2010
expect no log time: the clock set to 2099

# a platform without a clock: nothing to show or set
press enc1
clock none
wait 400ms
press enc4
wait 400ms
expect ui clock.state == no clock here
turn enc4 5
press enc4
expect ui clock.state == no clock here
