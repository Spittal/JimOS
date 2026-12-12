boot seed bundled   # TODO: among the bundled set still
# A recording is its WAV (the owner, 2026-12-12): album/recording.wav and no file beside it. Read back at start from
# the WAV alone: the length from its audio's size, the name from its LIST/INFO chunk, and the recorder's saved state
# (its overview) from the "jims" chunk the core wrote after the audio. A WAV copied in over USB, with neither chunk or
# with a name alone, is read back the same, its overview empty. Run: jimos module test recorder. Goldens: golden/album-wav-bare.png,
# album-wav-named.png, album-wav-back.png, looked at.

# ---- a bare WAV: the 44-byte header and half a second of audio (data/chord.wav), there before the start ----
store put data/chord.wav album/recording.wav
wait 700ms
press usb
expect ui bar.mode == album
expect log album: recording read back: frames 22050, no saved state
expect ui recorder.length == 0:00.5
expect ui recorder.state == stop
expect no ui recorder.name
expect screen golden/album-wav-bare.png      # its length, the overview's frame empty
expect audio silent
press t2                                    # it plays, from storage
wait 200ms
expect ui recorder.state == play
expect audio active
wait 1s
expect audio silent                         # to its end
press t3
expect ui recorder.state == stop
expect no log album: renaming                # left as it is
expect no store album/recording.wav holds jims

# ---- a WAV with a chunk JimOS doesn't know and a LIST/INFO name, no saved state (data/named.wav) ----
store put data/named.wav album/recording.wav
module load build:jmod/org.jimos.recorder.jmod    # the recorder put again, as at a start
wait 300ms
press synth
press usb
expect log album: recording read back: frames 11025, no saved state
expect ui recorder.length == 0:00.2
expect ui recorder.name == COPIED
expect screen golden/album-wav-named.png
press t2
wait 100ms
expect audio active
wait 400ms
expect no log album: renaming                # the name is the WAV's already: nothing rewritten
expect store album/recording.wav holds a chunk of another program

# ---- a recording made here: its state in the WAV, and back from it ----
press t1
down c4
wait 1s
up c4
wait 500ms
press t3
wait 300ms
expect log album: recording saved
expect store album/recording.wav riff
expect store album/recording.wav holds jims
expect store album/recording.wav holds org.jimos.recorder
expect no store album/recording.state
expect no ui recorder.name                  # a new recording: unnamed
expect ui recorder.length == 0:01.5
press t3                                    # stopped: the head to the start, as a recording read back has it
expect screen golden/album-wav-back.png      # the overview as recorded
module load build:jmod/org.jimos.recorder.jmod
wait 300ms
press synth
press usb
expect log album: recording read back: frames 68355
expect no log album: recording read back: frames 68355, no saved state
expect ui recorder.length == 0:01.5
expect screen golden/album-wav-back.png      # read back: the same screen, the overview from the WAV
press t2
wait 200ms
expect audio active
