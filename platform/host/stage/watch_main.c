/* jimos-watch (issue #107): the stage in a window, live. A source's stream (stream.h) comes on stdin: the simulator's
 * through its socket, the unit's through tools/device_stream.py; the window shows it in the website's drawing of the
 * unit (stage.c), plays its sound, and sends what a person does back on stdout as the simulator's commands ("down c4",
 * "up c4", "turn enc1 1"), which the source carries out. SDL2, so the same on macOS, Linux and Windows.
 *
 * usage: jimos-watch [--title TEXT] [--frameless] [--sound-device NAME] [--no-sound] [--no-screen] [--save PATH]
 *                    [--keys]
 *   --frameless       the screen alone at 4x
 *   --sound-device    the sound from a recording device named like NAME (the unit's USB audio), not the stream's
 *   --no-sound        none played (a --sound-device is still recorded, for --save)
 *   --no-screen       no window, until stdin ends
 *   --save PATH       the stream as it came, and a --sound-device's sound in it as JAUD on the stream's clock: what
 *                     `jimos watch --record` makes its video of
 *   --keys            the computer's keys and what they press, then exit
 *
 * The mouse: a press on a key holds it until the release; on an encoder's cap it presses the encoder; the wheel over an
 * encoder turns it. The keyboard: KEYS below (by position, whatever the layout). It ends when stdin ends or the window
 * is closed. */
#define SDL_MAIN_HANDLED
#include <SDL.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "stage.h"
#include "stream.h"
#include "watch_macos.h"

#define RATE 44100
#define RING_FRAMES 16384u     /* the sound between its source and the output: 371 ms at most */
#define DEVICE_SPARE_MS 2      /* the sound kept spare at its lowest, behind a recording device, at first */
#define STREAM_SPARE_MS 4      /* and behind the stream */
#define SPARE_STEP_MS 3        /* each time it runs dry once playing, the spare grows by this */
#define SPARE_MOST_MS 100
#define WINDOW_BLOCKS 43       /* the output's blocks a window: 250 ms */
#define SHED_MOST 64           /* frames shed a window once settled (1.5 ms: a small step, never a gap) */
#define SETTLING_MS 1000u      /* its first second: a device's start comes in bursts, and doesn't count */
#define AUDIO_BLOCK 128        /* frames a callback, in and out */

typedef struct {
    SDL_Scancode code;
    const char *name;   /* jim/input.h's key, or an encoder ("enc1") turned `turn` detents */
    int turn;
    const char *label;  /* for --keys */
} key_map;

/* By position (scancodes, as on a US keyboard): the unit's keyboard from F3 on the home row, its sharps above; the
 * sound keys on the number row; the mode keys and T1-T4 on F1-F8; the encoders on pairs down the bottom row. */
static const key_map KEYS[] = {
    { SDL_SCANCODE_A, "f3", 0, "A" },      { SDL_SCANCODE_W, "f3#", 0, "W" },   { SDL_SCANCODE_S, "g3", 0, "S" },
    { SDL_SCANCODE_E, "g3#", 0, "E" },     { SDL_SCANCODE_D, "a3", 0, "D" },    { SDL_SCANCODE_R, "a3#", 0, "R" },
    { SDL_SCANCODE_F, "b3", 0, "F" },      { SDL_SCANCODE_G, "c4", 0, "G" },    { SDL_SCANCODE_Y, "c4#", 0, "Y" },
    { SDL_SCANCODE_H, "d4", 0, "H" },      { SDL_SCANCODE_U, "d4#", 0, "U" },   { SDL_SCANCODE_J, "e4", 0, "J" },
    { SDL_SCANCODE_K, "f4", 0, "K" },      { SDL_SCANCODE_O, "f4#", 0, "O" },   { SDL_SCANCODE_L, "g4", 0, "L" },
    { SDL_SCANCODE_P, "g4#", 0, "P" },     { SDL_SCANCODE_SEMICOLON, "a4", 0, ";" },
    { SDL_SCANCODE_LEFTBRACKET, "a4#", 0, "[" },                                 { SDL_SCANCODE_APOSTROPHE, "b4", 0, "'" },
    { SDL_SCANCODE_1, "s1", 0, "1" },      { SDL_SCANCODE_2, "s2", 0, "2" },    { SDL_SCANCODE_3, "s3", 0, "3" },
    { SDL_SCANCODE_4, "s4", 0, "4" },      { SDL_SCANCODE_5, "s5", 0, "5" },    { SDL_SCANCODE_6, "s6", 0, "6" },
    { SDL_SCANCODE_7, "s7", 0, "7" },      { SDL_SCANCODE_8, "s8", 0, "8" },    { SDL_SCANCODE_9, "seq", 0, "9" },
    { SDL_SCANCODE_F1, "synth", 0, "F1" }, { SDL_SCANCODE_F2, "drum", 0, "F2" }, { SDL_SCANCODE_F3, "tape", 0, "F3" },
    { SDL_SCANCODE_F4, "mixer", 0, "F4" }, { SDL_SCANCODE_F5, "t1", 0, "F5" },  { SDL_SCANCODE_F6, "t2", 0, "F6" },
    { SDL_SCANCODE_F7, "t3", 0, "F7" },    { SDL_SCANCODE_F8, "t4", 0, "F8" },
    { SDL_SCANCODE_SPACE, "play", 0, "space" },      { SDL_SCANCODE_RETURN, "rec", 0, "return" },
    { SDL_SCANCODE_BACKSPACE, "stop", 0, "backspace" }, { SDL_SCANCODE_LEFT, "left", 0, "left arrow" },
    { SDL_SCANCODE_RIGHT, "right", 0, "right arrow" }, { SDL_SCANCODE_LSHIFT, "shift", 0, "shift" },
    { SDL_SCANCODE_RSHIFT, "shift", 0, "shift" },    { SDL_SCANCODE_TAB, "help", 0, "tab" },
    { SDL_SCANCODE_GRAVE, "tempo", 0, "`" },         { SDL_SCANCODE_MINUS, "lift", 0, "-" },
    { SDL_SCANCODE_EQUALS, "drop", 0, "=" },         { SDL_SCANCODE_BACKSLASH, "split", 0, "\\" },
    { SDL_SCANCODE_0, "mic", 0, "0" },               { SDL_SCANCODE_RIGHTBRACKET, "usb", 0, "]" },
    { SDL_SCANCODE_Z, "enc1", -1, "Z" },   { SDL_SCANCODE_X, "enc1", 1, "X" },  { SDL_SCANCODE_C, "enc2", -1, "C" },
    { SDL_SCANCODE_V, "enc2", 1, "V" },    { SDL_SCANCODE_B, "enc3", -1, "B" }, { SDL_SCANCODE_N, "enc3", 1, "N" },
    { SDL_SCANCODE_M, "enc4", -1, "M" },   { SDL_SCANCODE_COMMA, "enc4", 1, "," },
};

static stage *the_stage;
static SDL_mutex *lock;
static SDL_AudioDeviceID out_dev, in_dev; /* SDL's, where the sound isn't native (watch_macos.c) */
static int have_out, have_in;              /* an output fed from the ring; a recording device heard */
static int stream_sound = 1;
static volatile int ended; /* stdin's end */
/* The picture is shown on the stream's clock, `shown_delay` behind it: a packet when its time comes, so a quick tap is
 * lit for as long as it was held and the picture is in step with the sound (held as far behind, below). The stream's
 * clock: SDL's ticks less `offset`. */
typedef struct queued {
    struct queued *next;
    uint64_t came; /* SDL's performance counter (JIMOS_WATCH_TRACE) */
    stage_packet p;
} queued;
static queued *waiting, **waiting_end = &waiting; /* arrival order; `lock` */
static uint32_t shown_delay;                       /* ms */
static int showing;                                /* a window: the packets wait to be shown */
static SDL_mutex *save_lock;          /* the file and the clock below: the stream's reader and the recording device */
static FILE *save;                    /* --save */
static int64_t offset;                /* SDL's ticks less the stream's time: the least any packet came with */
static int have_offset;
static int64_t offset_least;          /* the least in this OFFSET_WINDOW_MS: the clocks drift apart, slowly */
static uint32_t offset_window;
#define OFFSET_WINDOW_MS 5000u

/* How far behind the stream the picture is shown: as far as the sound is heard (the ring's mean and the blocks in
 * and out; the unit's own lead before its USB sound, 256 frames), so a key is seen as it is heard; without sound, the
 * unit's log lines' jitter (read 100 times a second) or the simulator's. Estimated: the devices' own latency isn't
 * known here. */
#define BLOCK_MS ((AUDIO_BLOCK * 1000u + RATE - 1u) / RATE) /* AUDIO_BLOCK's, rounded up */
#define UNIT_LEAD_MS 6u    /* platform/op1/src/usb.c's AUDIO_LEAD */
#define LOG_JITTER_MS 15u /* tools/device_watch.py reads the unit's log every 10 ms */
#define STREAM_JITTER_MS 5u
static void set_shown_delay(void);

/* The stream's time now, as shown. */
static uint32_t shown_now(void)
{
    SDL_LockMutex(save_lock);
    const uint32_t t = (uint32_t)((int64_t)SDL_GetTicks() - offset - shown_delay);
    SDL_UnlockMutex(save_lock);
    return t;
}

/* The presses and releases shown here before the source said so: its own JKEY for each is not shown again (a quick
 * tap would light the key a second time). Forgotten after ECHO_MS, if the source never says (a refused key). */
#define ECHOES 32
#define ECHO_MS 1000u
static struct {
    char name[17];
    uint8_t action;
    uint32_t at; /* SDL's ticks; 0 free */
} echoes[ECHOES];

static int echoed(const stage_packet *p)
{
    if (strcmp(p->tag, "JKEY") || p->size < 3 || p->payload[0] == STAGE_TURN) {
        return 0;
    }
    const uint32_t now = SDL_GetTicks();
    for (int i = 0; i < ECHOES; i++) {
        if (echoes[i].at && now - echoes[i].at > ECHO_MS) {
            echoes[i].at = 0;
        }
        if (echoes[i].at && echoes[i].action == p->payload[0] && strlen(echoes[i].name) == p->size - 2 &&
            !memcmp(echoes[i].name, p->payload + 2, p->size - 2)) {
            echoes[i].at = 0;
            return 1;
        }
    }
    return 0;
}

static uint64_t shown_since; /* JIMOS_WATCH_TRACE: when a key came or was pressed here, until it is presented */
static int tracing;

/* A person's command to the source; a press or release shown at once, not when the source says it happened (a round
 * trip through the unit and its log takes tens of ms). The source's own JKEY for it changes nothing more. A turn
 * waits for the source: shown here too, it would turn twice. */
static void command(const char *text)
{
    fputs(text, stdout);
    fputc('\n', stdout);
    fflush(stdout);
    const int down = !strncmp(text, "down ", 5), up = !strncmp(text, "up ", 3);
    if (down || up) {
        const char *name = text + (down ? 5 : 3);
        uint8_t payload[2 + 16] = { down ? STAGE_DOWN : STAGE_UP, 0 };
        const size_t n = strlen(name) < 16 ? strlen(name) : 16;
        memcpy(payload + 2, name, n);
        SDL_LockMutex(lock);
        stage_packet p = { "JKEY", shown_now(), (uint32_t)(2 + n), payload };
        stage_apply(the_stage, &p);
        for (int i = 0; i < ECHOES; i++) {
            if (!echoes[i].at) {
                memcpy(echoes[i].name, name, n);
                echoes[i].name[n] = 0;
                echoes[i].action = payload[0];
                echoes[i].at = SDL_GetTicks() | 1u;
                break;
            }
        }
        if (tracing && !shown_since) {
            shown_since = SDL_GetPerformanceCounter();
        }
        SDL_UnlockMutex(lock);
    }
}

/* The sound from its source (the stream's JAUD, or the recording device's callback) to the output's callback, through
 * a ring. Played once a block and `spare` are there (and again after running dry). Its delay is steered by its lowest:
 * the fill just before a read, least over a window. Above a block and `spare`, the delay is more than the source's
 * bursts need: the excess is shed, all of it in the first second, at most SHED_MOST frames a window after (the two
 * clocks drift a few parts a million). Each time it runs dry once settled, `spare` grows a step. So it keeps the least
 * delay this computer's sound allows, found as it plays (a device's blocks can come in bursts tens of ms apart,
 * whatever block size was asked for). */
static int16_t ring[RING_FRAMES * 2];
static uint32_t ring_in, ring_out, spare; /* frames written, read; kept spare at the lowest */
static int primed;
static uint32_t playing_since; /* SDL's ticks when it first played */
static SDL_SpinLock ring_lock;
static uint32_t window_blocks, window_least, window_sum, held_ms; /* held_ms: the mean delay in the ring, last window */
static uint32_t dry, shed, heard_gap, heard_frames;               /* for JIMOS_WATCH_TRACE */

static void ring_push(const int16_t *pcm, uint32_t frames)
{
    SDL_AtomicLock(&ring_lock);
    for (uint32_t i = 0; i < frames; i++, ring_in++) {
        ring[(ring_in % RING_FRAMES) * 2] = pcm[i * 2];
        ring[(ring_in % RING_FRAMES) * 2 + 1] = pcm[i * 2 + 1];
    }
    if (ring_in - ring_out > RING_FRAMES) {
        ring_out = ring_in - RING_FRAMES;
    }
    SDL_AtomicUnlock(&ring_lock);
}

static void play(void *unused, Uint8 *out, int bytes)
{
    (void)unused;
    int16_t *o = (int16_t *)out;
    const uint32_t want = (uint32_t)bytes / 4u;
    uint32_t n = 0;
    SDL_AtomicLock(&ring_lock);
    const uint32_t fill = ring_in - ring_out;
    if (!primed && fill >= want + spare) {
        primed = 1;
        playing_since = playing_since ? playing_since : SDL_GetTicks() | 1u;
    }
    if (primed) {
        window_least = window_blocks && window_least < fill ? window_least : fill;
        window_sum += fill;
        if (++window_blocks == WINDOW_BLOCKS) {
            const int settled = SDL_GetTicks() - playing_since > SETTLING_MS;
            const uint32_t excess = window_least > want + spare ? window_least - (want + spare) : 0;
            const uint32_t d = settled && excess > SHED_MOST ? SHED_MOST : excess;
            ring_out += d;
            shed += d;
            held_ms = (window_sum / WINDOW_BLOCKS - d) * 1000u / RATE;
            window_blocks = window_sum = 0;
        }
        const uint32_t have = ring_in - ring_out;
        n = have < want ? have : want;
        for (uint32_t i = 0; i < n; i++, ring_out++) {
            o[i * 2] = ring[(ring_out % RING_FRAMES) * 2];
            o[i * 2 + 1] = ring[(ring_out % RING_FRAMES) * 2 + 1];
        }
        if (n < want) {
            primed = 0;
            dry++;
            window_blocks = window_sum = 0;
            if (SDL_GetTicks() - playing_since > SETTLING_MS && spare < (uint32_t)RATE * SPARE_MOST_MS / 1000u) {
                spare += (uint32_t)RATE * SPARE_STEP_MS / 1000u;
            }
        }
    }
    SDL_AtomicUnlock(&ring_lock);
    memset(o + n * 2, 0, (want - n) * 4u);
}

static int reader(void *unused)
{
    (void)unused;
    stage_packet p;
    while (stage_stream_read(stdin, &p) > 0) {
        SDL_LockMutex(save_lock); /* saved as it came (and not once the file is closed) */
        if (save) {
            stage_stream_write(save, p.tag, p.time_ms, p.payload, p.size);
        }
        if (strcmp(p.tag, "JAUD")) {
            const uint32_t now = SDL_GetTicks();
            const int64_t late = (int64_t)now - p.time_ms;
            if (!have_offset || late < offset) {
                offset = late;
                have_offset = 1;
            }
            if (!offset_window || late < offset_least) {
                offset_least = late;
            }
            if (!offset_window || now - offset_window >= OFFSET_WINDOW_MS) {
                /* the least of a window above the offset: the source's clock runs slow; follow it a ms at most (a
                 * window of late log lines alone must not move the picture) */
                if (offset_window && offset_least > offset) {
                    offset++;
                }
                offset_window = now | 1u;
                offset_least = late;
            }
        }
        SDL_UnlockMutex(save_lock);
        if (!strcmp(p.tag, "JAUD")) {
            if (stream_sound && have_out) {
                ring_push((const int16_t *)p.payload, p.size / 4u);
            }
            continue;
        }
        queued *q = showing ? malloc(sizeof *q + p.size) : NULL;
        if (!q) {
            continue;
        }
        q->next = NULL;
        q->came = SDL_GetPerformanceCounter();
        q->p = p;
        q->p.payload = (uint8_t *)(q + 1);
        memcpy(q->p.payload, p.payload, p.size);
        SDL_LockMutex(lock);
        if (echoed(&p)) {
            free(q);
        } else {
            *waiting_end = q;
            waiting_end = &q->next;
        }
        SDL_UnlockMutex(lock);
    }
    ended = 1;
    return 0;
}

/* What the recording device has, as it comes: played, and saved at the stream's time it was heard (its last frame
 * now). */
static void heard(void *unused, Uint8 *in, int bytes)
{
    (void)unused;
    const uint32_t frames = (uint32_t)bytes / 4u;
    static uint32_t last; /* for JIMOS_WATCH_TRACE: the most since it last said (it sets both to 0) */
    const uint32_t t = SDL_GetTicks();
    if (last && t - last > heard_gap) {
        heard_gap = t - last;
    }
    heard_frames = frames > heard_frames ? frames : heard_frames;
    last = t;
    if (have_out) {
        ring_push((const int16_t *)in, frames);
    }
    SDL_LockMutex(save_lock);
    if (save && have_offset) {
        const int64_t at = (int64_t)SDL_GetTicks() - offset - (int64_t)frames * 1000 / RATE;
        stage_stream_write(save, "JAUD", (uint32_t)at, in, frames * 4u);
    }
    SDL_UnlockMutex(save_lock);
}

/* The sound from a recording device named like `part` (the unit's USB audio): played on the default output (unless
 * that is the device itself: it would go round), and saved. */
static int open_device_sound(const char *part)
{
    const int n = SDL_GetNumAudioDevices(1);
    const char *found = NULL;
    for (int i = 0; i < n; i++) {
        const char *name = SDL_GetAudioDeviceName(i, 1);
        if (name && strstr(name, part)) {
            found = name;
            break;
        }
    }
    if (!found) {
        fprintf(stderr, "jimos-watch: no recording device named like %s: no sound\n", part);
        return -1;
    }
    char *out_name = NULL;
    SDL_AudioSpec out_spec;
#if SDL_VERSION_ATLEAST(2, 24, 0)
    if (out_dev && SDL_GetDefaultAudioInfo(&out_name, &out_spec, 0) == 0 && out_name && strstr(out_name, part)) {
        fprintf(stderr, "jimos-watch: this computer's output is the unit itself: none played (it would go round)\n");
        SDL_CloseAudioDevice(out_dev);
        out_dev = 0;
        have_out = 0;
    }
    SDL_free(out_name);
#endif
    const SDL_AudioSpec want = { .freq = RATE, .format = AUDIO_S16LSB, .channels = 2, .samples = AUDIO_BLOCK,
                                 .callback = heard };
    SDL_AudioSpec got;
    in_dev = SDL_OpenAudioDevice(found, 1, &want, &got, 0);
    if (in_dev && tracing) {
        fprintf(stderr, "jimos-watch: %s gives %d frames a block\n", found, got.samples);
    }
    if (!in_dev) {
        fprintf(stderr, "jimos-watch: can't open %s: %s: no sound\n", found, SDL_GetError());
        return -1;
    }
    SDL_PauseAudioDevice(in_dev, 0);
    have_in = 1;
    fprintf(stderr, "jimos-watch: sound from %s\n", found);
    return 0;
}

static void set_shown_delay(void)
{
    SDL_AtomicLock(&ring_lock);
    const uint32_t held = held_ms ? held_ms : (AUDIO_BLOCK + spare) * 1000u / RATE;
    SDL_AtomicUnlock(&ring_lock);
    const uint32_t heard = !have_out ? 0 : have_in ? held + 2u * BLOCK_MS + UNIT_LEAD_MS : held + BLOCK_MS;
    const uint32_t jitter = have_in ? LOG_JITTER_MS : STREAM_JITTER_MS;
    SDL_LockMutex(save_lock);
    shown_delay = heard > jitter ? heard : jitter;
    SDL_UnlockMutex(save_lock);
}

static int usage(void)
{
    fprintf(stderr, "usage: jimos-watch [--title TEXT] [--frameless] [--sound-device NAME] [--no-sound] [--no-screen] "
                    "[--save PATH] [--keys] (the stream on stdin)\n");
    return 2;
}

int main(int argc, char **argv)
{
    const char *title = "JimOS", *sound_device = NULL, *save_path = NULL;
    int frameless = 0, no_sound = 0, no_screen = 0;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--title") && i + 1 < argc) {
            title = argv[++i];
        } else if (!strcmp(argv[i], "--frameless")) {
            frameless = 1;
        } else if (!strcmp(argv[i], "--sound-device") && i + 1 < argc) {
            sound_device = argv[++i];
        } else if (!strcmp(argv[i], "--no-sound")) {
            no_sound = 1;
        } else if (!strcmp(argv[i], "--no-screen")) {
            no_screen = 1;
        } else if (!strcmp(argv[i], "--save") && i + 1 < argc) {
            save_path = argv[++i];
        } else if (!strcmp(argv[i], "--keys")) {
            printf("jimos watch: the computer's keys (by position, as on a US keyboard)\n");
            for (size_t k = 0; k < sizeof KEYS / sizeof KEYS[0]; k++) {
                if (KEYS[k].turn) {
                    printf("  %-12s %s %s\n", KEYS[k].label, KEYS[k].name,
                           KEYS[k].turn < 0 ? "turned anticlockwise" : "turned clockwise");
                } else {
                    printf("  %-12s %s\n", KEYS[k].label, KEYS[k].name);
                }
            }
            printf("  the mouse: a click holds a key, presses an encoder; the wheel turns an encoder\n");
            return 0;
        } else {
            return usage();
        }
    }
    if (save_path && !(save = fopen(save_path, "wb"))) {
        fprintf(stderr, "jimos-watch: --save %s: can't write it\n", save_path);
        return 1;
    }
    tracing = getenv("JIMOS_WATCH_TRACE") != NULL;
#ifdef SIGPIPE
    signal(SIGPIPE, SIG_IGN); /* the source gone: its stdin's end says so */
#endif
    if (SDL_Init((no_screen ? 0 : SDL_INIT_VIDEO) | (no_sound && !sound_device ? 0 : SDL_INIT_AUDIO)) != 0) {
        fprintf(stderr, "jimos-watch: SDL: %s\n", SDL_GetError());
        return 1;
    }
    the_stage = stage_new(frameless ? STAGE_VIEW_SCREEN : STAGE_VIEW_UNIT);
    lock = SDL_CreateMutex();
    save_lock = SDL_CreateMutex();
    if (!the_stage || !lock || !save_lock) {
        fprintf(stderr, "jimos-watch: out of memory\n");
        return 1;
    }
    stream_sound = !sound_device;
    spare = (uint32_t)RATE * (sound_device ? DEVICE_SPARE_MS : STREAM_SPARE_MS) / 1000u;
    if ((!no_sound || sound_device) &&
        watch_native_sound(no_sound ? NULL : play, sound_device, heard, AUDIO_BLOCK, &have_out, &have_in) < 0) {
        if (!no_sound) { /* SDL's sound */
            const SDL_AudioSpec want = { .freq = RATE, .format = AUDIO_S16LSB, .channels = 2, .samples = AUDIO_BLOCK,
                                         .callback = play };
            SDL_AudioSpec got;
            out_dev = SDL_OpenAudioDevice(NULL, 0, &want, &got, 0);
            if (out_dev && tracing) {
                fprintf(stderr, "jimos-watch: the output takes %d frames a block\n", got.samples);
            }
            if (!out_dev) {
                fprintf(stderr, "jimos-watch: no sound output: %s\n", SDL_GetError());
            }
            have_out = out_dev != 0;
        }
        if (sound_device) {
            open_device_sound(sound_device);
        }
        if (out_dev) {
            SDL_PauseAudioDevice(out_dev, 0); /* silent until the ring has a block and its spare */
        }
    }
    const int w = stage_width(the_stage), h = stage_height(the_stage);
    SDL_Window *window = NULL;
    SDL_Renderer *renderer = NULL;
    SDL_Texture *texture = NULL;
    if (!no_screen) {
        SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "best");
        SDL_Rect usable = { 0, 0, 1440, 900 };
        SDL_GetDisplayUsableBounds(0, &usable);
        int ww = usable.w * 9 / 10, wh = ww * h / w;
        if (wh > usable.h * 9 / 10) {
            wh = usable.h * 9 / 10;
            ww = wh * w / h;
        }
        window = SDL_CreateWindow(title, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, ww, wh,
                                  SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI);
        renderer = window ? SDL_CreateRenderer(window, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC) : NULL;
        texture = renderer ? SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGB24, SDL_TEXTUREACCESS_STREAMING, w, h) : NULL;
        if (!texture) {
            fprintf(stderr, "jimos-watch: SDL: %s\n", SDL_GetError());
            return 1;
        }
        SDL_RenderSetLogicalSize(renderer, w, h); /* letterboxed, and the mouse in the stage's pixels */
        SDL_UpdateTexture(texture, NULL, stage_pixels(the_stage), w * 3);
        stage_dirty(the_stage, &(int){ 0 }, &(int){ 0 }, &(int){ 0 }, &(int){ 0 });
    }
    showing = renderer != NULL;
    SDL_CreateThread(reader, "stream", NULL);
    const char *held_by_mouse = NULL;
    float wheel = 0;
    int quit = 0;
    uint32_t traced = 0;
    while (!quit && !ended) {
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            if (e.type == SDL_QUIT) {
                quit = 1;
            } else if ((e.type == SDL_KEYDOWN || e.type == SDL_KEYUP) && !(e.key.keysym.mod & (KMOD_GUI | KMOD_CTRL))) {
                for (size_t k = 0; k < sizeof KEYS / sizeof KEYS[0]; k++) {
                    const key_map *m = &KEYS[k];
                    if (m->code != e.key.keysym.scancode) {
                        continue;
                    }
                    char text[32];
                    if (m->turn) { /* an encoder turns at each press, and as the key repeats */
                        if (e.type == SDL_KEYDOWN) {
                            snprintf(text, sizeof text, "turn %s %d", m->name, m->turn);
                            command(text);
                        }
                    } else if (!e.key.repeat) {
                        snprintf(text, sizeof text, "%s %s", e.type == SDL_KEYDOWN ? "down" : "up", m->name);
                        command(text);
                    }
                    break;
                }
            } else if (e.type == SDL_MOUSEBUTTONDOWN && e.button.button == SDL_BUTTON_LEFT) {
                SDL_LockMutex(lock);
                held_by_mouse = stage_hit(the_stage, e.button.x, e.button.y);
                SDL_UnlockMutex(lock);
                if (held_by_mouse) {
                    char text[32];
                    snprintf(text, sizeof text, "down %s", held_by_mouse);
                    command(text);
                }
            } else if (e.type == SDL_MOUSEBUTTONUP && e.button.button == SDL_BUTTON_LEFT && held_by_mouse) {
                char text[32];
                snprintf(text, sizeof text, "up %s", held_by_mouse);
                command(text);
                held_by_mouse = NULL;
            } else if (e.type == SDL_MOUSEWHEEL) {
                int mx, my;
                float lx, ly;
                SDL_GetMouseState(&mx, &my);
                SDL_RenderWindowToLogical(renderer, mx, my, &lx, &ly);
                SDL_LockMutex(lock);
                const char *over = stage_hit(the_stage, (int)lx, (int)ly);
                SDL_UnlockMutex(lock);
                if (over && !strncmp(over, "enc", 3)) {
                    wheel += e.wheel.preciseY * (e.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -1 : 1);
                    for (; wheel >= 1 || wheel <= -1; wheel += wheel > 0 ? -1 : 1) {
                        char text[32];
                        snprintf(text, sizeof text, "turn %s %d", over, wheel > 0 ? 1 : -1);
                        command(text);
                    }
                }
            }
        }
        if (tracing && SDL_GetTicks() - traced >= 2000u) {
            SDL_AtomicLock(&ring_lock);
            const uint32_t fill = ring_in - ring_out;
            SDL_AtomicUnlock(&ring_lock);
            fprintf(stderr, "jimos-watch: sound %.1f ms in the ring now, %u ms on average, %.1f ms spare; ran dry %u "
                    "times, %u frames shed; heard in blocks of at most %u frames, at most %u ms apart; the picture "
                    "%u ms behind\n", fill * 1000.0 / RATE, (unsigned)held_ms, spare * 1000.0 / RATE, (unsigned)dry,
                    (unsigned)shed, (unsigned)heard_frames, (unsigned)heard_gap, (unsigned)shown_delay);
            traced = SDL_GetTicks();
            heard_gap = heard_frames = 0;
        }
        if (renderer) {
            int x0, y0, x1, y1, dirty;
            SDL_LockMutex(lock);
            set_shown_delay();
            const uint32_t now = shown_now();
            for (queued **at = &waiting; *at;) { /* each packet whose time has come, in the order they came */
                queued *q = *at;
                if ((int32_t)(q->p.time_ms - now) > 0) {
                    at = &q->next;
                    continue;
                }
                stage_apply(the_stage, &q->p);
                if (tracing && !strcmp(q->p.tag, "JKEY") && !shown_since) {
                    shown_since = q->came;
                }
                *at = q->next;
                if (waiting_end == &q->next) {
                    waiting_end = at;
                }
                free(q);
            }
            stage_time(the_stage, now); /* a light goes out on time */
            dirty = stage_dirty(the_stage, &x0, &y0, &x1, &y1);
            if (dirty) {
                const SDL_Rect r = { x0, y0, x1 - x0, y1 - y0 };
                SDL_UpdateTexture(texture, &r, stage_pixels(the_stage) + ((size_t)y0 * w + x0) * 3, w * 3);
            }
            SDL_UnlockMutex(lock);
            SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
            SDL_RenderClear(renderer);
            SDL_RenderCopy(renderer, texture, NULL, NULL);
            SDL_RenderPresent(renderer); /* paced by the display (vsync) */
            SDL_LockMutex(lock);
            if (shown_since) {
                fprintf(stderr, "jimos-watch: a key presented %.1f ms after it came\n",
                        (double)(SDL_GetPerformanceCounter() - shown_since) * 1000.0 / SDL_GetPerformanceFrequency());
                shown_since = 0;
            }
            SDL_UnlockMutex(lock);
        } else {
            SDL_Delay(10);
        }
    }
    watch_native_stop(); /* the recording device's callbacks over: the last of its sound saved */
    if (in_dev) {
        SDL_CloseAudioDevice(in_dev);
    }
    SDL_LockMutex(save_lock);
    const int unsaved = save && fclose(save) != 0;
    save = NULL;
    SDL_UnlockMutex(save_lock);
    if (unsaved) {
        fprintf(stderr, "jimos-watch: --save %s: can't write it\n", save_path);
        return 1;
    }
    SDL_Quit();
    return 0;
}
