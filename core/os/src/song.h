/* The song on the storage (song.c; E302; docs/further-reading/plans/tape.md, "The six-minute tape: the design"): the multitrack's
 * chunks and its table, as files in the folder tape/ (ADR 0011), moved to and from the multitrack's big memory a short
 * step a main-loop pass. Private to the core: services.c gives the multitrack the tracks service's requests and checks
 * who may ask; this does the files. Main loop only: the audio path never comes here. */
#ifndef JIM_OS_SONG_H
#define JIM_OS_SONG_H

#include <stdint.h>

#include "jim/module.h"

#define JIM_SONG_DIR "tape"
#define JIM_SONG_QUEUE 16u

enum { JIM_SONG_FETCH = 1, JIM_SONG_KEEP, JIM_SONG_COMMIT, JIM_SONG_TABLE };

/* The tracks service's state of the song (jim/module.h's jim_tracks_song). */
extern jim_tracks_song jim_service_song;

/* The multitrack's big memory, which the requests name places in: told every pass (jim_song_step's caller). */
void jim_song_memory(uint8_t *memory, uint32_t bytes);
/* The multitrack was put or taken away: what waits is dropped (each answered -1), nothing more is written to its
 * memory. */
void jim_song_reset(void);
/* A request (jim/module.h, jim_tracks_service): `op` a JIM_SONG_*; fetch: `extra` nonzero is urgent; commit: `extra`
 * is used_at; table: `bytes` is max. 0 taken, -1 refused. Main loop only (services.c refuses the audio path's). */
int jim_song_ask(uint32_t op, uint32_t chunk, uint32_t at, uint32_t bytes, uint32_t extra);
/* A step: at most one read of a few KB, or one write, or one removal. */
void jim_song_step(uint32_t now_ms);
/* 1 while a request waits or chunks the table dropped are still being removed. */
int jim_song_busy(void);
/* How many of the storage's `changes` (jim_storage_info) were the song's own: a listing of the other files is as
 * good after them as before. */
uint32_t jim_song_own_changes(void);

#endif
