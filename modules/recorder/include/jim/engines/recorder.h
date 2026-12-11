/* The recorder (docs/plans/m5-mix.md, ADR 0009): one recording of the master, after its effects, on the COM key.
 * Kind JIM_MODULE_RECORDER, in the recorder slot. */
#ifndef JIM_ENGINES_RECORDER_H
#define JIM_ENGINES_RECORDER_H

#include "jim/module.h"

/* The recording lives at the start of its bulk: interleaved stereo 16-bit frames (left, right), in the processor's
 * byte order (little-endian on the unit and the simulator's hosts). bulk_used() gives its bytes, 0 while recording:
 * the host writes "recording.wav" when it turns nonzero, and at start fills bulk from that file, then load()s the
 * saved state (the length). */
#define JIM_RECORDER_FILE "recording.wav"
#define JIM_RECORDER_STATE_SAVE 3u /* state_version (E362: 2, the name; E364: 3, the overview's zoom; 1, 2 still load) */
#define JIM_RECORDER_BULK (16u * 1024u * 1024u) /* asked for: ~95 s; the unit's slow arena gives ~14 MB (E106) */
/* M7: with a ring (the album service) a recording may be longer than its memory, up to an album side: 6 minutes. */
#define JIM_RECORDER_MAX_FRAMES (6u * 60u * 44100u)

extern const jim_module jim_engine_recorder;

#endif
