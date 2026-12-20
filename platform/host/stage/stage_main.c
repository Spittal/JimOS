/* jimos-stage (issue #107): a stream (stream.h) as a video's frames and its sound, for `jimos sim --record` and
 * `jimos watch --record`, which give them to ffmpeg.
 *
 * usage: jimos-stage --size [--frameless]              the frames' size, "WIDTHxHEIGHT"
 *        jimos-stage STREAM --video OUT [--frameless]  the frames, raw RGB, 30 a second ("-": stdout) from the stream's
 *                                                      first packet to its last (or its sound's end, if later)
 *        jimos-stage STREAM --wav OUT.wav              its JAUD sound as a 16-bit stereo WAV at 44.1 kHz
 *        jimos-stage STREAM --png OUT.png [--at MS] [--frameless]   one frame as a PNG: the stream's end, or MS in
 *
 * A frame shows every packet up to its time. Exit status: 0 done, 1 a broken stream or an unwritable output, 2 bad
 * arguments. */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "png.h"
#include "stage.h"
#include "stream.h"

#define FPS 30u

static int usage(void)
{
    fprintf(stderr, "usage: jimos-stage --size [--frameless] | STREAM --video OUT|- [--frameless] | STREAM --wav OUT.wav"
                    " | STREAM --png OUT.png [--at MS] [--frameless]\n");
    return 2;
}

static void put32(uint8_t *b, uint32_t v)
{
    b[0] = (uint8_t)v;
    b[1] = (uint8_t)(v >> 8);
    b[2] = (uint8_t)(v >> 16);
    b[3] = (uint8_t)(v >> 24);
}

#define GAP_MS 100 /* a sound packet this much past the sound's end so far: the gap is silence (a device's dropout) */

static int wav(FILE *in, const char *path)
{
    FILE *out = fopen(path, "wb");
    if (!out) {
        fprintf(stderr, "jimos-stage: %s: %s\n", path, strerror(errno));
        return 1;
    }
    uint8_t h[44] = "RIFF....WAVEfmt ";
    put32(h + 16, 16);
    h[20] = 1, h[22] = 2; /* PCM, stereo */
    put32(h + 24, 44100);
    put32(h + 28, 44100 * 4);
    h[32] = 4, h[34] = 16;
    memcpy(h + 36, "data", 4);
    fwrite(h, 1, sizeof h, out);
    uint32_t bytes = 0, start = 0;
    stage_packet p;
    int got, first = 1;
    static const uint8_t quiet[4096];
    while ((got = stage_stream_read(in, &p)) > 0) {
        if (first) {
            start = p.time_ms;
            first = 0;
        }
        if (!strcmp(p.tag, "JAUD")) {
            /* a packet that starts past where the sound has come to by more than GAP_MS: silence until it */
            const int32_t t = (int32_t)(p.time_ms - start);
            const uint64_t due = t > 0 ? (uint64_t)t * 44100u / 1000u * 4u : 0;
            while (due > bytes + (uint64_t)GAP_MS * 44100u / 1000u * 4u) {
                const uint32_t n = due - bytes < sizeof quiet ? (uint32_t)(due - bytes) : (uint32_t)sizeof quiet;
                fwrite(quiet, 1, n, out);
                bytes += n;
            }
            fwrite(p.payload, 1, p.size & ~3u, out);
            bytes += p.size & ~3u;
        }
    }
    put32(h + 4, 36 + bytes);
    put32(h + 40, bytes);
    fseek(out, 0, SEEK_SET);
    fwrite(h, 1, sizeof h, out);
    if (fclose(out) != 0 || got < 0) {
        fprintf(stderr, "jimos-stage: %s\n", got < 0 ? "a broken stream" : strerror(errno));
        return 1;
    }
    return 0;
}

static int png(stage *s, const char *path)
{
    if (jim_png_write(path, stage_width(s), stage_height(s), stage_pixels(s))) {
        fprintf(stderr, "jimos-stage: can't write %s\n", path);
        return 1;
    }
    return 0;
}

int main(int argc, char **argv)
{
    const char *stream = NULL, *video = NULL, *wav_out = NULL, *png_out = NULL;
    long at = -1;
    int frameless = 0, size = 0;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--frameless")) {
            frameless = 1;
        } else if (!strcmp(argv[i], "--size")) {
            size = 1;
        } else if (!strcmp(argv[i], "--video") && i + 1 < argc) {
            video = argv[++i];
        } else if (!strcmp(argv[i], "--wav") && i + 1 < argc) {
            wav_out = argv[++i];
        } else if (!strcmp(argv[i], "--png") && i + 1 < argc) {
            png_out = argv[++i];
        } else if (!strcmp(argv[i], "--at") && i + 1 < argc) {
            at = strtol(argv[++i], NULL, 10);
        } else if (argv[i][0] != '-' && !stream) {
            stream = argv[i];
        } else {
            return usage();
        }
    }
    stage *s = stage_new(frameless ? STAGE_VIEW_SCREEN : STAGE_VIEW_UNIT);
    if (!s) {
        fprintf(stderr, "jimos-stage: out of memory\n");
        return 1;
    }
    if (size) {
        printf("%dx%d\n", stage_width(s), stage_height(s));
        return 0;
    }
    if (!stream || (!!video + !!wav_out + !!png_out) != 1) {
        return usage();
    }
    FILE *in = fopen(stream, "rb");
    if (!in) {
        fprintf(stderr, "jimos-stage: %s: %s\n", stream, strerror(errno));
        return 1;
    }
    if (wav_out) {
        return wav(in, wav_out);
    }
    FILE *out = NULL;
    if (video) {
        out = strcmp(video, "-") ? fopen(video, "wb") : stdout;
        if (!out) {
            fprintf(stderr, "jimos-stage: %s: %s\n", video, strerror(errno));
            return 1;
        }
    }
    const size_t frame_bytes = (size_t)stage_width(s) * stage_height(s) * 3;
    uint32_t start = 0, next = 0; /* the stream's first time; the next frame's number */
    uint64_t end_ms = 0; /* the sound's end, as wav() places it */
    int first = 1, got, failed = 0;
    stage_packet p;
    while ((got = stage_stream_read(in, &p)) > 0) {
        if (first) {
            start = p.time_ms;
            first = 0;
        }
        const uint32_t t = (int32_t)(p.time_ms - start) > 0 ? p.time_ms - start : 0; /* before the start: at it */
        if (png_out && at >= 0 && t > (uint32_t)at) {
            break;
        }
        /* the frames due before this packet: each shows everything before it */
        while (out && (uint64_t)next * 1000u < (uint64_t)t * FPS) {
            stage_time(s, start + (uint32_t)((uint64_t)next * 1000u / FPS));
            failed |= fwrite(stage_pixels(s), 1, frame_bytes, out) != frame_bytes;
            next++;
        }
        if (!strcmp(p.tag, "JAUD")) {
            const uint64_t ms = (uint64_t)(p.size / 4) * 1000u / 44100u;
            end_ms = (t > end_ms + GAP_MS ? t : end_ms) + ms;
        }
        stage_apply(s, &p);
    }
    if (got < 0) {
        fprintf(stderr, "jimos-stage: %s: a broken stream\n", stream);
        return 1;
    }
    if (png_out) {
        return png(s, png_out);
    }
    while ((uint64_t)next * 1000u < end_ms * FPS) {
        stage_time(s, start + (uint32_t)((uint64_t)next * 1000u / FPS));
        failed |= fwrite(stage_pixels(s), 1, frame_bytes, out) != frame_bytes;
        next++;
    }
    if (next == 0) { /* a frame at least */
        failed |= fwrite(stage_pixels(s), 1, frame_bytes, out) != frame_bytes;
        next++;
    }
    if (out != stdout) {
        failed |= fclose(out) != 0;
    } else {
        failed |= fflush(out) != 0;
    }
    if (failed) {
        fprintf(stderr, "jimos-stage: can't write the frames: %s\n", strerror(errno));
        return 1;
    }
    fprintf(stderr, "jimos-stage: %u frames, %dx%d\n", next, stage_width(s), stage_height(s));
    stage_free(s);
    return 0;
}
