# Naming the album (E360; the owner, 2026-12-10). On the album's page (COM) T4 asks the album service to name it: the
# core's text entry (the UI kit's, E355) opens over the page with the name in it ("ALBUM" while it has none). An orange
# click keeps the name typed, a blue click leaves it as it was, a key that leaves the page leaves the entry. The name
# is the core's, kept beside the recording (album/name, a line of text), and the recorder shows it under the overview.
# Run: jimos test. Goldens: golden/album-name*.png, looked at.

wait 700ms
press usb
expect ui bar.mode == album
expect no ui recorder.name                  # none yet
press t1                                    # a recording to name
down c4
wait 300ms
up c4
press t3
wait 100ms
expect store album/recording.wav

# ---- T4: the entry, the default name in it ----
press t4
wait 100ms
expect ui text.title == name the album
expect ui text == ALBUM
expect ui text.cursor == 5
expect ui bar.crumbs == album / name
expect ui bar.back == blue
expect no ui recorder.state

# Shift + left deletes it back to nothing, then "LIVE 1": blue for the letters, green for the digit, right to commit
down shift
press left
press left
press left
press left
press left
up shift
expect ui text.cursor == 0
turn enc1 12                                # L
press right
turn enc1 9                                 # I
press right
turn enc1 22                                # V
press right
turn enc1 5                                 # E
press right
press right                                 # at the end: a space
turn enc2 2                                 # green: the digits, 0 then 1
expect ui text == LIVE 1
expect ui text.choosing == green

# While it shows: white and orange turns, the T keys and the number keys are the entry's (nothing recorded, nothing
# moved); the keyboard still plays
turn enc3 -10
turn enc4 5
press t1
press s3
expect ui text == LIVE 1
press c4
expect audio active
expect screen golden/album-name.png

down help
expect ui help == album / name
expect ui hint.1 == blue click: cancel
expect ui hint.3 == orange click: keep it
expect screen golden/album-name-help.png
up help

# ---- an orange click keeps it: shown on the page, beside the recording in the storage ----
press enc4
expect log album: named LIVE 1
expect no ui text
expect ui recorder.name == LIVE 1
expect ui recorder.state == stop            # T1 while naming recorded nothing
expect store album/name
expect screen golden/album-named.png

# ---- a blue click leaves it as it was ----
press t4
wait 100ms
expect ui text == LIVE 1
turn enc1 1
press enc1
expect log album: naming left: the name as it was
expect no ui text
expect ui recorder.name == LIVE 1

# ---- a key that leaves the page leaves the entry: nothing kept ----
press t4
wait 100ms
expect ui text == LIVE 1
down shift
press left
up shift
press synth
expect no ui text
press usb
expect ui recorder.name == LIVE 1
expect no ui text

# ---- read back from the storage: the recorder put again (as at start), the name with it ----
module load build:jmod/org.jimos.recorder.jmod
wait 300ms
press synth
press usb
expect ui recorder.name == LIVE 1
expect ui recorder.length == 0:00.3

# The owner's own change to the file (disk mode) is what is read next
store put data/album_name.txt album/name
module load build:jmod/org.jimos.recorder.jmod
wait 300ms
press synth
press usb
expect ui recorder.name == Side B
press t4
wait 100ms
expect ui text == SIDE B                    # the entry starts from it, in capitals (E363)
press enc1
