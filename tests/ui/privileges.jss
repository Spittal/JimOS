# Privileged or isolated is what a module file's manifest declares (ADR 0019 as amended 2026-12-09, SAFETY.md S10;
# E276): "privileged": true and it runs as JimOS's own code does, otherwise isolated, however the file arrives. Nobody
# grants it: there is no question on the unit, and the grants file of before (system/privileged) is neither read nor
# written; one a unit still holds is left as it is.
# - A file that doesn't declare it runs isolated: keep, an effect; status, a utility (E288: its state is its own
#   memory while its page is open), whose page works.
# - A file that declares it runs privileged: the status utility's and the drive's code, each under a manifest that
#   declares it without needing to (tools/mkjmod.py warns when it builds such a file; the unit runs it as it says).
#   The same page, the same rows.
# - No kind needs privileges (E285: the tape, the mixer, the recorder; E288: the utilities), so nothing is refused
#   for not declaring them.
# Run: jimos test.

wait 700ms
store put data/keep_trim_42.txt system/privileged     # a file an older JimOS left: any bytes
module load build:jmod/org.jimos.keep.jmod
wait 100ms
expect log module: loaded org.jimos.keep (sim), isolated
module load build:jmod/org.jimos.status.jmod
wait 100ms
expect log module: loaded org.jimos.status (sim), isolated
down shift
press help
up shift
turn enc4 4
press enc4                       # the utilities
turn enc4 5
expect ui list.selected == status
press enc4
expect ui bar.crumbs == utilities / status
expect ui status.up == 0:00:01
press enc1                       # back to the list
module load build:jmod/test/status-9.0.0.jmod
wait 100ms
expect log module: replaced org.jimos.status (sim), privileged
press enc4
expect ui bar.crumbs == utilities / status
expect ui status.up == 0:00:01
press enc1
expect no log needs "privileged": true in its module.json
module load build:jmod/test/drive-4.0.0.jmod
wait 100ms
expect log module: replaced org.jimos.drive (sim), privileged

# the default set: isolated, every kind
expect log module: loaded org.jimos.gears (disk), isolated
expect log module: loaded org.jimos.reverb (disk), isolated
expect log module: loaded org.jimos.metronome (disk), isolated
expect log module: loaded org.jimos.tape (disk), isolated
expect log module: loaded org.jimos.mixer (disk), isolated
expect log module: loaded org.jimos.recorder (disk), isolated
expect log module: loaded org.jimos.stack (disk), isolated
expect log module: loaded org.jimos.clock (disk), isolated

# nothing asks, nothing is granted, the old file is as it was
expect no ui privileges
expect no log asks for privileges
expect no log granted
expect store system/privileged
