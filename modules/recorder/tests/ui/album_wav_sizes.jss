# A WAV whose header and file disagree about how much audio there is (the owner, 2026-12-12: a recording is its WAV;
# a WAV is anyone's format, so it may be wrong). Read back by the smaller of what the header says and what the file
# holds: playback stops at the real end and the page shows the real length. Run: jimos module test recorder.

# ---- the header says twice the audio the file holds (data/overlong.wav: 0.25 s there, 0.5 s claimed) ----
store put data/overlong.wav album/recording.wav
wait 700ms
press usb
expect ui bar.mode == album
expect log album: the WAV's header says 88200 bytes of audio, the file holds 44100: read as 44100
expect log album: recording read back: frames 11025, no saved state
expect ui recorder.length == 0:00.2          # what is there, not the 0:00.5 the header claims
expect ui recorder.state == stop
press t2
wait 100ms
expect ui recorder.state == play
expect audio active
wait 1s
expect audio silent
expect ui recorder.state == stop            # it reached the real end and stopped there: no waiting for audio that isn't
expect ui recorder.time == 0:00.2

# ---- the file is longer than its header says: bytes after the audio that are no chunks (data/trailing.wav) ----
store put data/trailing.wav album/recording.wav
module load self    # the recorder put again, as at a start
wait 300ms
press synth
press usb
expect log album: recording read back: frames 11025, no saved state
expect no log album: the WAV's header says 44100
expect ui recorder.length == 0:00.2          # by its header
expect no ui recorder.name
press t2
wait 100ms
expect audio active
wait 1s
expect audio silent                         # the bytes after the audio are not played
expect ui recorder.state == stop
expect ui recorder.time == 0:00.2

# ---- shorter than a WAV's 44-byte header (data/stub.wav): no recording ----
store put data/stub.wav album/recording.wav
module load self
wait 300ms
press synth
press usb
expect log album: a file shorter than a WAV's header: no recording
expect ui recorder.length == 0:00.0
press t2                                    # nothing to play
wait 200ms
expect audio silent
