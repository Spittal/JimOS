/* Storage for the core and the sample library (jim/store.h, ADR 0009). Main loop only: JIM_COLD. */
#include "jim/store.h"

#include "jim/gfx.h"
#include "jim/hal.h"
#include "jim/module.h"

JIM_COLD int jim_store_name_ok(const char *name)
{
    if (!name || !name[0] || name[0] == '.') {
        return 0;
    }
    unsigned n = 0;
    for (; name[n]; n++) {
        const char c = name[n];
        const int ok = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == ' ' || c == '.' || c == '_' ||
                       c == '-';
        if (!ok || n >= JIM_STORE_NAME_MAX) {
            return 0;
        }
    }
    return 1;
}

/* `dir` checked (names joined by '/'), then `dir/name` into `path`; 0, or -1. A null name: the directory alone. */
JIM_COLD static int join(char path[JIM_STORE_PATH_MAX + 1u], const char *dir, const char *name)
{
    if (!dir || !dir[0] || (name && !jim_store_name_ok(name))) {
        return -1;
    }
    char part[JIM_STORE_NAME_MAX + 2u];
    unsigned p = 0, at = 0;
    for (unsigned i = 0;; i++) { /* each part of the directory a valid name */
        const char c = dir[i];
        if (c == '/' || c == 0) {
            part[p] = 0;
            if (!jim_store_name_ok(part)) {
                return -1;
            }
            p = 0;
            if (!c) {
                break;
            }
        } else if (p > JIM_STORE_NAME_MAX) {
            return -1;
        } else {
            part[p++] = c;
        }
        if (at >= JIM_STORE_PATH_MAX) {
            return -1;
        }
        path[at++] = c;
    }
    path[at] = 0;
    if (name) {
        if (at + 1u + JIM_STORE_NAME_MAX > JIM_STORE_PATH_MAX) {
            return -1;
        }
        jim_str_append(path, JIM_STORE_PATH_MAX + 1u, "/");
        jim_str_append(path, JIM_STORE_PATH_MAX + 1u, name);
    }
    return 0;
}

JIM_COLD int jim_store_list(const char *dir, unsigned index, char name[JIM_STORE_NAME_MAX + 1u], uint32_t *bytes)
{
    char path[JIM_STORE_PATH_MAX + 1u];
    if (join(path, dir, 0)) {
        return -1;
    }
    /* the HAL lists directories too, and names the core never writes (cut to fit): the `index`-th of the files */
    char entry[JIM_STORE_NAME_MAX + 2u];
    uint32_t size = 0;
    int is_dir = 0;
    for (uint32_t i = 0; jim_hal_store_list(path, i, entry, sizeof entry, &size, &is_dir) == 0; i++) {
        if (is_dir || !jim_store_name_ok(entry)) {
            continue;
        }
        if (index-- == 0) {
            jim_str_copy(name, JIM_STORE_NAME_MAX + 1u, entry);
            if (bytes) {
                *bytes = size;
            }
            return 0;
        }
    }
    return -1;
}

JIM_COLD int32_t jim_store_read(const char *dir, const char *name, uint32_t offset, void *buf, uint32_t max)
{
    char path[JIM_STORE_PATH_MAX + 1u];
    return join(path, dir, name) ? -1 : jim_hal_store_read(path, offset, buf, max);
}

JIM_COLD int jim_store_write(const char *dir, const char *name, const void *buf, uint32_t bytes)
{
    char path[JIM_STORE_PATH_MAX + 1u];
    return join(path, dir, name) ? -1 : jim_hal_store_write(path, buf, bytes, 0, 0);
}

JIM_COLD int jim_store_remove(const char *dir, const char *name)
{
    char path[JIM_STORE_PATH_MAX + 1u];
    return join(path, dir, name) ? -1 : jim_hal_store_remove(path);
}

/* ---- the sample library ---- */

JIM_COLD static int is_wav(const char *name, unsigned *stem)
{
    unsigned n = 0;
    while (name[n]) {
        n++;
    }
    if (n < 5u || name[n - 4u] != '.' || name[n - 3u] != 'w' || name[n - 2u] != 'a' || name[n - 1u] != 'v') {
        return 0;
    }
    *stem = n - 4u;
    return 1;
}

/* The `index`-th .wav file of the library: its file name. 0, or -1. */
JIM_COLD static int nth_sample_bytes(uint32_t index, char file[JIM_STORE_NAME_MAX + 1u], uint32_t *bytes)
{
    uint32_t seen = 0;
    for (unsigned i = 0; jim_store_list(JIM_SAMPLES_DIR, i, file, bytes) == 0; i++) {
        unsigned stem;
        if (is_wav(file, &stem) && seen++ == index) {
            return 0;
        }
    }
    return -1;
}

JIM_COLD static int nth_sample(uint32_t index, char file[JIM_STORE_NAME_MAX + 1u])
{
    return nth_sample_bytes(index, file, 0);
}

JIM_COLD uint32_t jim_samples_bytes(uint32_t index)
{
    char file[JIM_STORE_NAME_MAX + 1u];
    uint32_t bytes = 0;
    return nth_sample_bytes(index, file, &bytes) ? 0u : bytes;
}

JIM_COLD uint32_t jim_samples_count(void)
{
    char file[JIM_STORE_NAME_MAX + 1u];
    uint32_t n = 0;
    while (nth_sample(n, file) == 0) {
        n++;
    }
    return n;
}

JIM_COLD int jim_samples_name(uint32_t index, char *out, uint32_t max)
{
    char file[JIM_STORE_NAME_MAX + 1u];
    unsigned stem;
    if (nth_sample(index, file) || !is_wav(file, &stem) || !max) {
        return -1;
    }
    file[stem] = 0;
    jim_str_copy(out, max, file);
    return 0;
}

JIM_COLD static uint32_t le32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

JIM_COLD static uint32_t le16(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8;
}

/* A WAV file's 16-bit mono 44.1 kHz PCM frames into `into`: bytes read, or -1. */
JIM_COLD static int32_t read_wav(const char *file, void *into, uint32_t max_bytes)
{
    uint8_t h[24];
    if (jim_store_read(JIM_SAMPLES_DIR, file, 0, h, 12) != 12 || le32(h) != 0x46464952u || le32(h + 8) != 0x45564157u) {
        return -1; /* not "RIFF....WAVE" */
    }
    int format_ok = 0;
    uint32_t at = 12;
    for (int chunks = 0; chunks < 32; chunks++) {
        if (jim_store_read(JIM_SAMPLES_DIR, file, at, h, 8) != 8) {
            return -1;
        }
        const uint32_t id = le32(h), size = le32(h + 4);
        if (id == 0x20746D66u) { /* "fmt " */
            if (size < 16u || jim_store_read(JIM_SAMPLES_DIR, file, at + 8u, h + 8, 16) != 16) {
                return -1;
            }
            format_ok = le16(h + 8) == 1u && le16(h + 10) == 1u && le32(h + 12) == JIM_SAMPLE_RATE &&
                        le16(h + 22) == 16u;
        } else if (id == 0x61746164u) { /* "data" */
            if (!format_ok) {
                return -1;
            }
            const uint32_t n = size < max_bytes ? size : max_bytes;
            return jim_store_read(JIM_SAMPLES_DIR, file, at + 8u, into, n & ~1u);
        }
        at += 8u + size + (size & 1u);
    }
    return -1;
}

JIM_COLD int32_t jim_samples_read(uint32_t index, void *into, uint32_t max_bytes)
{
    char file[JIM_STORE_NAME_MAX + 1u];
    return nth_sample(index, file) ? -1 : read_wav(file, into, max_bytes);
}

JIM_COLD int32_t jim_samples_read_named(const char *name, void *into, uint32_t max_bytes)
{
    char file[JIM_STORE_NAME_MAX + 1u];
    jim_str_copy(file, sizeof file - 4u, name);
    jim_str_append(file, sizeof file, ".wav");
    return read_wav(file, into, max_bytes);
}

JIM_COLD static void put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

JIM_COLD int jim_samples_add(const void *frames, uint32_t bytes, char *name, uint32_t name_max)
{
    char stem[16], file[JIM_STORE_NAME_MAX + 1u], probe[4];
    for (unsigned n = 1; n <= 99u; n++) {
        jim_str_copy(stem, sizeof stem, n < 10u ? "sample 0" : "sample ");
        char digits[4];
        jim_decimal(digits, (int32_t)n);
        jim_str_append(stem, sizeof stem, digits);
        jim_str_copy(file, sizeof file, stem);
        jim_str_append(file, sizeof file, ".wav");
        if (jim_store_read(JIM_SAMPLES_DIR, file, 0, probe, 1) >= 0) {
            continue; /* taken */
        }
        uint8_t h[44] = { 'R', 'I', 'F', 'F', 0, 0, 0, 0, 'W', 'A', 'V', 'E', 'f', 'm', 't', ' ', 16, 0, 0, 0, 1, 0, 1, 0,
                          0, 0, 0, 0, 0, 0, 0, 0, 2, 0, 16, 0, 'd', 'a', 't', 'a', 0, 0, 0, 0 };
        bytes &= ~1u;
        put32(h + 4, 36u + bytes);
        put32(h + 24, JIM_SAMPLE_RATE);
        put32(h + 28, JIM_SAMPLE_RATE * 2u);
        put32(h + 40, bytes);
        char path[JIM_STORE_PATH_MAX + 1u];
        if (join(path, JIM_SAMPLES_DIR, file) || jim_hal_store_write(path, h, sizeof h, frames, bytes)) {
            return -1;
        }
        jim_str_copy(name, name_max, stem);
        return 0;
    }
    return -1; /* 99 samples called "sample NN" already */
}
