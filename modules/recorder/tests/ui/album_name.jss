boot seed bundled   # TODO: among the bundled set still
# Naming the album (E360; the owner, 2026-12-10). On the album's page (COM) T4 asks the album service to name it: the
# core's text entry (the UI kit's, E355) opens over the page with the name in it ("ALBUM" while it has none). An orange
# click gives the name typed back to the recorder, a blue click leaves it as it was, a key that leaves the page leaves
# the entry. E362 (the owner, 2026-12-11): the name is the recorder's, shown under the overview; it tells the core,
# which writes it into the WAV (a LIST/INFO chunk with INAM after the audio), when the recording is saved or, named
# after, by copying the WAV in the background. A new recording starts unnamed. A recording is its WAV (the owner,
# 2026-12-12): no file beside it; the recorder's saved state is a chunk in it ("jims"), kept through a rename, and
# the name read back is the WAV's. Run: jimos module test recorder. Golden: golden/album-named.png, looked at.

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
expect ui text.title == name the album
expect ui text == LIVE 1
expect ui text.cursor == 5

down help
expect ui help == album / name
expect ui hint.1 == blue click: cancel
expect ui hint.3 == orange click: keep it
up help

# ---- an orange click gives it to the recorder: shown on its page, kept in its state, and into the WAV ----
expect store album/recording.wav riff
expect no store album/recording.wav holds INAM   # saved unnamed
expect store album/recording.wav holds jims      # the recorder's saved state, in the WAV
expect no store album/recording.state            # nothing beside it
press enc4
expect log album: named LIVE 1
expect no ui text
expect ui recorder.name == LIVE 1
expect ui recorder.state == stop            # T1 while naming recorded nothing
expect screen golden/album-named.png
wait 1s
expect log album: renaming the recording: LIVE 1
expect log album: renamed the recording: LIVE 1
expect store album/recording.wav riff       # the LIST chunk counted in RIFF's size
expect store album/recording.wav holds INAM
expect store album/recording.wav holds LIVE 1
expect store album/recording.wav holds org.jimos.recorder   # its saved state copied with it
expect no store album/recording.state
expect no store album/name                  # nothing of the core's beside it (E360's file)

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

# ---- read back: the recorder put again (as at start), the name from the WAV, the WAV left as it is ----
module load build:jmod/org.jimos.recorder.jmod
wait 300ms
press synth
press usb
expect ui recorder.name == LIVE 1
expect ui recorder.length == 0:00.3
expect no log album: renaming the recording: (none)
press t4
wait 100ms
expect ui text == LIVE 1                    # the entry starts from the recorder's name
press enc1

# ---- a new recording starts unnamed: the WAV without a name ----
press t1
down c4
wait 3s
up c4
press t3
wait 300ms
expect no ui recorder.name
expect store album/recording.wav riff
expect no store album/recording.wav holds INAM

# ---- named, then named again while that rename runs: it is left, the newest written; playback goes on ----
press t4
wait 100ms
expect ui text == ALBUM
down shift
press left
up shift
press enc4                                  # ALBU
expect log album: named ALBU
expect log album: renaming the recording: ALBU
press t2
expect ui recorder.state == play            # playing from the old file while the new one is written
expect audio active
press t4
wait 100ms
down shift
press left
up shift
press enc4
expect log album: named ALB
expect log album: renaming again, left: ALBU
expect no log album: renamed the recording: ALB
wait 12s                                    # the simulator copies about 60 KB a second (its passes are 33 ms)
expect log album: renamed the recording: ALB
expect no log album: renamed the recording: ALBU
press t3
expect store album/recording.wav riff
expect store album/recording.wav holds ALB
expect no store album/recording.wav holds ALBU
expect store album/recording.wav holds jims

# ---- named while recording: the name goes in as it is saved, no rewrite ----
press t1
down c4
press t4
wait 100ms
expect ui text == ALBUM
down shift
press left
press left
press left
up shift
press enc4                                  # "AL"
expect log album: named AL
up c4
press t3
wait 300ms
expect log album: recording saved as AL
expect ui recorder.name == AL
expect store album/recording.wav riff
expect store album/recording.wav holds AL
module load build:jmod/org.jimos.recorder.jmod
wait 300ms
press synth
press usb
expect ui recorder.name == AL
