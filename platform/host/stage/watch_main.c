/* jimos-watch (issue #107): the stage in a window, live. A source's stream (stream.h) comes on stdin: the simulator's
 * through its socket, the unit's through tools/device_watch.py; the window shows it in the website's drawing of the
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
 * How it runs, all of it:
 *   the picture   each screen, key and turn is drawn when it arrives; nothing is held back. A key lights when the
 *                 source says it went down (the unit answers a press here in about 20 ms).
 *   the sound     waits in one ring at a fixed delay (sound.c), SOUND_MS, so it is heard that much after the picture.
 *                 The delay is a constant, chosen to cover the blocks this computer's sound comes and goes in.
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

#include "sound.h"
#include "stage.h"
#include "stream.h"
#include "watch_macos.h"

#define RATE 44100
#define SOUND_MS 40      /* the sound's delay in the ring, through the computer's own sound (watch_macos.c) */
#define SOUND_BLOCK 128  /* frames a callback there */
#define SDL_SOUND_MS 60  /* and through SDL's, which hands a recording device's sound over in blocks of 23 ms */
#define SDL_SOUND_BLOCK 512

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
static SDL_mutex *lock;       /* the stage: the stream's reader draws into it, the window shows it */
static int showing;           /* a window */
static int playing_stream;    /* the stream's own sound (JAUD) is played, not a recording device's */
static volatile int ended;    /* stdin's end */
static SDL_AudioDeviceID in_dev; /* SDL's recording device, where the sound isn't native */
static SDL_mutex *save_lock;  /* --save's file and clock: the stream's reader and the recording device */
static FILE *save;
static int64_t offset;        /* SDL's ticks less the stream's time, the least any packet came with: the stream's */
static int have_offset;       /* clock, for the recording device's sound in the file */

/* A person's command to the source. */
static void command(const char *text)
{
    fputs(text, stdout);
    fputc('\n', stdout);
    fflush(stdout);
}

static void play(void *unused, Uint8 *out, int bytes)
{
    (void)unused;
    sound_pull((int16_t *)out, (uint32_t)bytes / 4u);
}

/* The stream: saved as it came, its sound to the ring, the rest drawn now (on this computer's clock, so a key's light
 * and a turn's go out on time whatever the source's clock does). */
static int reader(void *unused)
{
    (void)unused;
    stage_packet p;
    while (stage_stream_read(stdin, &p) > 0) {
        const int sound = !strcmp(p.tag, "JAUD");
        SDL_LockMutex(save_lock);
        if (save) {
            stage_stream_write(save, p.tag, p.time_ms, p.payload, p.size);
        }
        const int64_t late = (int64_t)SDL_GetTicks() - p.time_ms;
        if (!sound && (!have_offset || late < offset)) {
            offset = late;
            have_offset = 1;
        }
        SDL_UnlockMutex(save_lock);
        if (sound) {
            if (playing_stream) {
                sound_push((const int16_t *)p.payload, p.size / 4u);
            }
        } else if (showing) {
            SDL_LockMutex(lock);
            p.time_ms = SDL_GetTicks();
            stage_apply(the_stage, &p);
            SDL_UnlockMutex(lock);
        }
    }
    ended = 1;
    return 0;
}

/* What the recording device has, as it comes: to the ring, and saved at the stream's time it was heard (its last
 * frame now). */
static void heard(void *unused, Uint8 *in, int bytes)
{
    (void)unused;
    const uint32_t frames = (uint32_t)bytes / 4u;
    sound_push((const int16_t *)in, frames);
    SDL_LockMutex(save_lock);
    if (save && have_offset) {
        const int64_t at = (int64_t)SDL_GetTicks() - offset - (int64_t)frames * 1000 / RATE;
        stage_stream_write(save, "JAUD", (uint32_t)at, in, frames * 4u);
    }
    SDL_UnlockMutex(save_lock);
}

/* SDL's sound, where the computer's own isn't used: the default output fed from the ring, and the recording device
 * named like `part` heard (never played on itself: it would go round). */
static void sdl_sound(int output, const char *part)
{
    SDL_AudioDeviceID out_dev = 0;
    const char *found = NULL;
    for (int i = 0, n = part ? SDL_GetNumAudioDevices(1) : 0; i < n && !found; i++) {
        const char *name = SDL_GetAudioDeviceName(i, 1);
        found = name && strstr(name, part) ? name : NULL;
    }
    if (part && !found) {
        fprintf(stderr, "jimos-watch: no recording device named like %s: no sound\n", part);
    }
#if SDL_VERSION_ATLEAST(2, 24, 0)
    char *out_name = NULL;
    SDL_AudioSpec out_spec;
    if (output && part && SDL_GetDefaultAudioInfo(&out_name, &out_spec, 0) == 0 && out_name && strstr(out_name, part)) {
        fprintf(stderr, "jimos-watch: this computer's output is the unit itself: none played (it would go round)\n");
        output = 0;
    }
    SDL_free(out_name);
#endif
    SDL_AudioSpec want = { .freq = RATE, .format = AUDIO_S16LSB, .channels = 2, .samples = SDL_SOUND_BLOCK }, got;
    if (output) {
        want.callback = play;
        out_dev = SDL_OpenAudioDevice(NULL, 0, &want, &got, 0);
        if (!out_dev) {
            fprintf(stderr, "jimos-watch: no sound output: %s\n", SDL_GetError());
        }
    }
    if (found) {
        want.callback = heard;
        in_dev = SDL_OpenAudioDevice(found, 1, &want, &got, 0);
        if (in_dev) {
            fprintf(stderr, "jimos-watch: sound from %s\n", found);
            SDL_PauseAudioDevice(in_dev, 0);
        } else {
            fprintf(stderr, "jimos-watch: can't open %s: %s: no sound\n", found, SDL_GetError());
        }
    }
    if (out_dev) {
        SDL_PauseAudioDevice(out_dev, 0);
    }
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
    const int tracing = getenv("JIMOS_WATCH_TRACE") != NULL;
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
    playing_stream = !sound_device && !no_sound;
    if (!no_sound || sound_device) {
        int out = 0, in = 0;
        sound_start(RATE * SOUND_MS / 1000u);
        if (watch_native_sound(no_sound ? NULL : play, sound_device, heard, SOUND_BLOCK, &out, &in) < 0) {
            sound_start(RATE * SDL_SOUND_MS / 1000u);
            sdl_sound(!no_sound, sound_device);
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
            fprintf(stderr, "jimos-watch: sound: %u ms waiting, %u gaps\n",
                    (unsigned)(sound_level() * 1000u / RATE), (unsigned)sound_gaps());
            traced = SDL_GetTicks();
        }
        if (renderer) {
            int x0, y0, x1, y1;
            SDL_LockMutex(lock);
            stage_time(the_stage, SDL_GetTicks()); /* a light goes out on time */
            if (stage_dirty(the_stage, &x0, &y0, &x1, &y1)) {
                const SDL_Rect r = { x0, y0, x1 - x0, y1 - y0 };
                SDL_UpdateTexture(texture, &r, stage_pixels(the_stage) + ((size_t)y0 * w + x0) * 3, w * 3);
            }
            SDL_UnlockMutex(lock);
            SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
            SDL_RenderClear(renderer);
            SDL_RenderCopy(renderer, texture, NULL, NULL);
            SDL_RenderPresent(renderer); /* paced by the display (vsync) */
        } else {
            SDL_Delay(10);
        }
    }
    const unsigned gaps = sound_gaps(); /* before the sound stops: its end is not one */
    watch_native_stop();               /* the recording device's callbacks over: the last of its sound saved */
    if (in_dev) {
        SDL_CloseAudioDevice(in_dev);
    }
    SDL_LockMutex(save_lock);
    const int unsaved = save && fclose(save) != 0;
    save = NULL;
    SDL_UnlockMutex(save_lock);
    if (gaps) {
        fprintf(stderr, "jimos-watch: the sound had %u gaps\n", gaps);
    }
    if (unsaved) {
        fprintf(stderr, "jimos-watch: --save %s: can't write it\n", save_path);
        return 1;
    }
    SDL_Quit();
    return 0;
}
