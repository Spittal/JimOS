/*
 * Storage for the core (ADR 0009): files by directory and name, over the platform's jim_hal_store_*. Main loop only;
 * each call may take milliseconds (the shell says "saving"). Module code never calls these: a module's data reaches
 * storage through the host (presets, the sample library), never directly.
 *
 * Names: 1 to JIM_STORE_NAME_MAX characters of [a-z0-9 ._-], not starting with '.'. Directories: names joined by
 * '/', at most JIM_STORE_PATH_MAX characters in all ("sounds/synth/org.jimos.gears"). Anything else is refused (-1).
 */
#ifndef JIM_STORE_H
#define JIM_STORE_H

#include <stdint.h>

#include "jim/module.h"

#define JIM_STORE_NAME_MAX 24u
#define JIM_STORE_PATH_MAX 96u

/* The `index`-th file of `dir` in name order, its size in `bytes` (may be null); 0, or -1 past the end. */
int jim_store_list(const char *dir, unsigned index, char name[JIM_STORE_NAME_MAX + 1u], uint32_t *bytes);
/* Up to `max` bytes of the file from `offset`: bytes read, or -1. */
int32_t jim_store_read(const char *dir, const char *name, uint32_t offset, void *buf, uint32_t max);
/* The whole file, atomically (the old one or the new, never half); its directories made. 0, or -1. */
int jim_store_write(const char *dir, const char *name, const void *buf, uint32_t bytes);
int jim_store_remove(const char *dir, const char *name);
/* E393: the same by a whole path ("data/com.x.y/file"), for the core's other writers; and the changes to the storage's
 * count (jim_storage_info) these four made that a listing needn't look at again: 0: all outside modules/ (the
 * modules folder's scan), 1: all the sample library doesn't list. */
int jim_store_write_path(const char *path, const void *buf, uint32_t bytes);
int jim_store_remove_path(const char *path);
uint32_t jim_store_own_changes(int library);
/* 1 if `name` is a valid file name. */
int jim_store_name_ok(const char *name);

/* The sample library (ADR 0011, E139): every audio file on the drive, where it is; nothing is imported. A sample is its
 * path ("content/audio/factory_synth/acidrone.raw"), a folder the directory holding it; the top lists the folders
 * that hold audio, JimOS's own (samples/) first. Audio: .wav (RIFF, 16-bit PCM, 44.1 kHz, mono or stereo), .aif and
 * .aiff (AIFF or AIFF-C uncompressed, the same), .raw (headerless 16-bit little-endian mono 44.1 kHz). Files under
 * 64 bytes are left out (placeholders). Main loop only. The jim_samples (jim/module.h) modules get. */
#define JIM_SAMPLES_DIR "samples"
#define JIM_SAMPLES_FOLDERS_MAX 64u
#define JIM_SAMPLES_FILES_MAX 768u
/* Every main-loop pass: the drive walked a step at a time (a directory listing or a few headers: on the unit about
 * 2 ms), once the storage is ready and again when its files change (polled every half second; kept until then). */
void jim_samples_step(uint32_t now_ms);
/* 1 while the drive is being walked (the rows shown are the last complete walk's, or none yet). */
int jim_samples_indexing(void);
/* `folder`'s rows ("": the top, the folders): how many, or -1 if there is no such folder. */
int32_t jim_samples_count(const char *folder);
/* The `index`-th row of `folder`: 0, or -1 past the end. */
int jim_samples_entry(const char *folder, uint32_t index, jim_sample_entry *out);
/* The path of the sample with `id` (jim_sample_entry.id) into `path`: 0, or -1 if there is none, or the id is from
 * an earlier walk of the drive (its files may have moved). */
int jim_samples_path(int32_t id, char *path, uint32_t max);
/* Up to `max_bytes` of the sample's 16-bit mono frames (stereo mixed down) from frame `frame` into `into` (a piece:
 * call again from where it ended for the rest): bytes read, 0 past its end, -1 not a sample (or no such file), -2 the
 * storage isn't ready yet. Any path, indexed or not. */
int32_t jim_samples_read(const char *path, uint32_t frame, void *into, uint32_t max_bytes);
/* Saves 16-bit mono frames as a new sample "samples/sample NN.wav" (the first free number, 01-99); its path into
 * `path`. 0, or -1. */
int jim_samples_add(const void *frames, uint32_t bytes, char *path, uint32_t path_max);
/* The functions above as modules get them (config->samples). */
extern const jim_samples jim_samples_library;

#endif
