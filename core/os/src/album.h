/* The album's recording on the storage, inside core/os (album.c; ADR 0010): streamed out as the recorder records, read
 * back into its ring around the playhead, renamed when the recorder tells a new name. Main loop only. */
#ifndef JIM_OS_ALBUM_H
#define JIM_OS_ALBUM_H

#include "jim/module.h"

#define JIM_ALBUM_DIR "album"
#define JIM_ALBUM_FILE "recording.wav"

/* A recorder given the album service was put (audio.c): its recording is read back once the storage is ready. */
void jim_album_put(const jim_module *e);
/* A module's file was replaced or forgotten (`now` null): the album follows it. */
void jim_album_replaced(const jim_module *old, const jim_module *now);
/* Every main-loop pass, with the recorder placed (null: none), its state and its big memory (the ring). At start the
 * recording's length and overview; while recording, the audio out of the ring to storage as it comes, then its end, its
 * header and the recorder's state beside it; otherwise the ring kept full around the playhead. */
void jim_album_step(const jim_module *e, void *state, uint8_t *bulk, uint32_t bulk_bytes);

#endif
