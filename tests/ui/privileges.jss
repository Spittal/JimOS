# A module file asking for privileges (ADR 0019, SAFETY.md S10): the first time it loads, the owner is asked on screen.
# An orange click grants them (the grant goes into the storage's system/privileged, bound to the file's CRC-32); a
# blue click or any other key keeps it isolated, and so does no answer within 30 s; a file declined isn't asked again.
# The simulator has no module files: `privileges ask` asks as the loader would for one.
# Run: jimos test. Golden: golden/privileges-question.png, looked at before committing.

down synth                                  # the OS starts on tape (the owner, 2026-12-09): this session's synth page
up synth
wait 100ms                                  # drawn before the question covers it
privileges ask org.example.fuzz fuzz 1234abcd
wait 100ms
expect log org.example.fuzz asks for privileges
expect ui privileges == fuzz asks for privileges
expect screen golden/privileges-question.png

# A blue click: it stays isolated, and isn't asked again for this file
press enc1
wait 100ms
expect log org.example.fuzz: stays isolated (the owner said no)
expect no ui privileges
privileges ask org.example.fuzz fuzz 1234abcd
wait 100ms
expect no ui privileges

# Another file of that id asks again; no answer within 30 s is a no
privileges ask org.example.fuzz fuzz 5678abcd
wait 100ms
expect ui privileges == fuzz asks for privileges
wait 31s
expect no ui privileges

# A third file: an orange click grants them, written to the storage
privileges ask org.example.fuzz fuzz 9abcdef0
wait 100ms
press enc4
wait 100ms
expect log org.example.fuzz: privileges granted by the owner
expect log granted org.example.fuzz (file 9ABCDEF0)
expect no ui privileges
expect store system/privileged
