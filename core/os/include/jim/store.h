/*
 * Storage for the core (ADR 0009): files by directory and name, over the platform's jim_hal_store_*. Main loop only;
 * each call may take milliseconds (the shell says "saving"). Module code never calls these: a module's data reaches
 * storage through the host (presets, the sample library), never directly.
 *
 * Names: 1 to JIM_STORE_NAME_MAX characters of [a-z0-9 ._-], not starting with '.'. Directories: names joined by
 * '/', at most JIM_STORE_PATH_MAX characters in all ("sounds/synth/org.jimos.sub"). Anything else is refused (-1).
 */
#ifndef JIM_STORE_H
#define JIM_STORE_H

#include <stdint.h>

#define JIM_STORE_NAME_MAX 24u
#define JIM_STORE_PATH_MAX 96u

/* The `index`-th file of `dir` in name order, its size in `bytes` (may be null); 0, or -1 past the end. */
int jim_store_list(const char *dir, unsigned index, char name[JIM_STORE_NAME_MAX + 1u], uint32_t *bytes);
/* Up to `max` bytes of the file from `offset`: bytes read, or -1. */
int32_t jim_store_read(const char *dir, const char *name, uint32_t offset, void *buf, uint32_t max);
/* The whole file, atomically (the old one or the new, never half); its directories made. 0, or -1. */
int jim_store_write(const char *dir, const char *name, const void *buf, uint32_t bytes);
int jim_store_remove(const char *dir, const char *name);
/* 1 if `name` is a valid file name. */
int jim_store_name_ok(const char *name);

/* The sample library (ADR 0009: samples live apart from sounds; browsed from the mic key). Its files are
 * "samples/NAME.wav": 16-bit mono 44.1 kHz PCM WAV. */
#define JIM_SAMPLES_DIR "samples"
/* How many samples, and the `index`-th's name (without ".wav"); 0, or -1 past the end. */
uint32_t jim_samples_count(void);
int jim_samples_name(uint32_t index, char *out, uint32_t max);
/* The `index`-th sample's file size in bytes (0 past the end): shown in the browser (the owner, 2026-12-03). */
uint32_t jim_samples_bytes(uint32_t index);
/* The `index`-th sample's 16-bit frames into `into`, at most `max_bytes`: bytes read, or -1 (no such sample, or not
 * 16-bit mono 44.1 kHz PCM WAV). By name: the same. */
int32_t jim_samples_read(uint32_t index, void *into, uint32_t max_bytes);
int32_t jim_samples_read_named(const char *name, void *into, uint32_t max_bytes);
/* Saves 16-bit mono frames as a new sample named "sample NN" (the first free number, 01-99); its name into `name`.
 * 0, or -1. */
int jim_samples_add(const void *frames, uint32_t bytes, char *name, uint32_t name_max);

#endif
