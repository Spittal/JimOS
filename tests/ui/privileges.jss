# Privileged or isolated is what a module file's manifest declares (ADR 0019 as amended 2026-12-09, SAFETY.md S10;
# E276): "privileged": true and it runs as JimOS's own code does, otherwise isolated, however the file arrives. Nobody
# grants it: there is no question on the unit, and the grants file of before (system/privileged) is neither read nor
# written; one a unit still holds is left as it is.
# - A file that doesn't declare it runs isolated (keep, an effect).
# - A file that declares it runs privileged: status, a utility, which can't run isolated; and the drive's code under a
#   manifest that declares it without needing to (tools/mkjmod.py warns when it builds such a file; the unit runs it
#   as it says).
# - A file that needs privileges and doesn't declare them is refused, with the reason (the status utility's code
#   under a manifest without it).
# Run: jimos test.

wait 700ms
store put data/keep_trim_42.txt system/privileged     # a file an older JimOS left: any bytes
module load build:jmod/org.jimos.keep.jmod
wait 100ms
expect log module: loaded org.jimos.keep (sim), isolated
module load build:jmod/org.jimos.status.jmod
wait 100ms
expect log module: loaded org.jimos.status (sim), privileged
module unload org.jimos.status
wait 200ms
module load build:jmod/test/status-9.0.0.jmod
wait 100ms
expect log refused: a utility's state is the core's
expect log needs "privileged": true in its module.json
expect no log loaded org.jimos.status (sim), isolated
module load build:jmod/test/drive-4.0.0.jmod
wait 100ms
expect log module: replaced org.jimos.drive (sim), privileged

# the default set: isolated, but for the kinds that can't be
expect log module: loaded org.jimos.gears (disk), isolated
expect log module: loaded org.jimos.reverb (disk), isolated
expect log module: loaded org.jimos.metronome (disk), isolated
expect log module: loaded org.jimos.tape (disk), privileged
expect log module: loaded org.jimos.mixer (disk), privileged
expect log module: loaded org.jimos.recorder (disk), privileged
expect log module: loaded org.jimos.stack (disk), privileged

# nothing asks, nothing is granted, the old file is as it was
expect no ui privileges
expect no log asks for privileges
expect no log granted
expect store system/privileged
