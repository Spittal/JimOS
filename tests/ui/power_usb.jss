# The power service's USB cable (E277), on the status utility's page: `usb` is power on the cable, read by the
# platform (on the OP-1 the USB controller's reading of the cable's power wire), whatever is at its other end;
# `computer` is a computer talking on it. The simulator's cable is the "usb" command's: power, computer, off, or none
# (the platform can't tell, as at start: the core then goes by the battery's charging alone, as before E277).

wait 700ms
module load build:jmod/org.jimos.status.jmod privileged
wait 100ms
down shift
press help
up shift
turn enc4 4
press enc4
turn enc4 5
expect ui list.selected == status
press enc4
wait 400ms
expect ui bar.crumbs == utilities / status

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
expect screen golden/power-usb-charger.png

# a charger, charging
battery 62 charging
wait 1100ms
expect ui status.battery == 62 %  charging  usb: power

# a computer talking on the cable, charging and then full
usb computer
wait 1100ms
expect ui status.battery == 62 %  charging  usb: computer
battery 100
wait 1100ms
expect ui status.battery == 100 %  usb: computer
expect screen golden/power-usb-computer.png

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
