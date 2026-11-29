#include "wav.h"

#include <stdio.h>
#include <stdlib.h>

struct jim_wav {
    FILE *file;
    uint32_t sample_rate;
    uint32_t frames;
    int error;
};

static void put_u16(FILE *f, uint16_t v)
{
    fputc(v & 0xFF, f);
    fputc(v >> 8, f);
}

static void put_u32(FILE *f, uint32_t v)
{
    put_u16(f, (uint16_t)(v & 0xFFFF));
    put_u16(f, (uint16_t)(v >> 16));
}

static void write_header(jim_wav *wav)
{
    FILE *f = wav->file;
    uint32_t data_bytes = wav->frames * 4u;
    fputs("RIFF", f);
    put_u32(f, 36u + data_bytes);
    fputs("WAVEfmt ", f);
    put_u32(f, 16);                    /* fmt chunk size */
    put_u16(f, 1);                     /* PCM */
    put_u16(f, 2);                     /* channels */
    put_u32(f, wav->sample_rate);
    put_u32(f, wav->sample_rate * 4u); /* byte rate */
    put_u16(f, 4);                     /* block align */
    put_u16(f, 16);                    /* bits per sample */
    fputs("data", f);
    put_u32(f, data_bytes);
}

jim_wav *jim_wav_open(const char *path, uint32_t sample_rate)
{
    jim_wav *wav = calloc(1, sizeof *wav);
    if (!wav) {
        return NULL;
    }
    wav->file = fopen(path, "wb");
    if (!wav->file) {
        free(wav);
        return NULL;
    }
    wav->sample_rate = sample_rate;
    write_header(wav);
    return wav;
}

void jim_wav_write(jim_wav *wav, const q31 *left, const q31 *right, uint32_t frames)
{
    for (uint32_t n = 0; n < frames; n++) {
        put_u16(wav->file, (uint16_t)q31_to_q15(left[n]));
        put_u16(wav->file, (uint16_t)q31_to_q15(right[n]));
    }
    wav->frames += frames;
}

int jim_wav_close(jim_wav *wav)
{
    int error = 0;
    if (fseek(wav->file, 0, SEEK_SET) != 0) {
        error = 1;
    } else {
        write_header(wav);
    }
    if (ferror(wav->file) || fclose(wav->file) != 0) {
        error = 1;
    }
    free(wav);
    return error;
}
