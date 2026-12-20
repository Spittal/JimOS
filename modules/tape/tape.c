/*
 * The tape (issue #48): the original OP-1's tape, from its guide's description of behaviour, with eight
 * tracks.
 *
 * Audio lives in a pool, the big memory the host gives (config.bulk), mono 16-bit, written only by recording and
 * only at its end: nothing ever writes audio a take already holds. A track is a short table of segments, sorted
 * and never overlapping: a stretch of tape [start, start + len) and where its samples are in the pool (`base`,
 * forward or reversed, so a take recorded with the tape running backwards plays back reversed). Segments with the
 * same `take` number are one take: what lift, drop, split, join and slide act on. A take's segments may have gaps
 * between them (two takes joined), and takes never interleave.
 *
 * So every edit is a change to a few table entries: instant, safe in the audio path, and a dropped copy of a take
 * never changes when the original is recorded over. Recording over material (overdub) writes the old audio plus the
 * input into new pool space and puts that over the old segments.
 *
 * The tape has one velocity (Q16 samples a frame): the playing speed (white) in its direction, rewind and fast
 * forward, plus the push of the blue encoder, which friction takes away. Playback reads every track at the head,
 * interpolated; recording writes at every whole sample the head crosses, so what is recorded while the tape is
 * pushed plays back faster or slower, as on tape (the owner, 2026-12-01).
 *
 * The tape tricks that leave the tape running (break, reverse, chop) play from a second head, the voice, and give
 * the sound back to the true head on release: the tape stays in time.
 *
 * The pool is longer than the memory (E303; tape.md, "The six-minute tape: the design"): it is cut into chunks of
 * 65,536 samples, each with its 256 peaks, and the big memory holds some of them, a slot each: the window. Where
 * there is storage (the tracks service's song) the rest are files there, and the main loop (background) asks the core
 * to fetch the chunks the head is coming to and to keep the ones recording filled, then the table. The audio path
 * only ever reads and writes the memory: a chunk that isn't here is silence, and nothing is recorded over sound that
 * isn't here to be heard. Without storage every chunk has its slot and the tape is as long as the memory.
 *
 * The pool's top only rises while recording; stopped, after an edit, it comes back down to the chunk past the last
 * sound a take or the clipboard uses (issue #80), so erased sound's room is recorded into again. Room under a kept
 * take isn't: nothing moves sound already recorded.
 *
 * Fixed point throughout; no 64-bit products (AGENTS.md).
 */
#include "jim/engines/tape.h"

#include <stddef.h>

#include "jim/dsp/osc_sine.h"
#include "jim/dsp/sample.h"
#include "jim/dsp/tick.h"
#include "jim/ui.h"

#define TRACKS JIM_TAPE_TRACKS
#define SEGS 32               /* segments a track */
#define CLIP 64               /* segments the clipboard holds (lift; shift + lift takes all tracks) */
#define UNITY 65536           /* Q16: one sample a frame */
#define RATE JIM_SAMPLE_RATE
#define TAPE_LEN (6u * 60u * RATE) /* six minutes of tape, as the OP-1's; recording is limited by the pool */
#define BAR (4u * 60u * RATE / JIM_TAPE_BPM) /* a 4/4 bar at JIM_TAPE_BPM: the grid without a clock */
/* The grid follows the clock (the owner, 2026-12-04: "the clock doesn't line up with the tape"): its beats are the
 * master tempo's, counted from the tape's start, where the tape puts the clock's beat 1 (ADR 0012: a LOCATE
 * with its head). A beat and a bar from the grid's tick (the state's grid_q16: the tempo's tick at rate 1, in frames
 * as recorded; beat_len, bar_len); a 16th, a quarter of a beat (step_len). Without a state, JIM_TAPE_BPM in 4/4.
 *
 * The core's state (ADR 0012): the tape's speed is the transport's rate (SET_RATE), so the click and the sequencers
 * follow it; a tempo set elsewhere puts the rate back to 1 and the tape reads that back as its speed (the OP-1's
 * rule). It posts START, STOP and RECORD as its transport changes, and follows them when others ask (rec held + a
 * key: RECORD). Its keys still come to it: what a key means for the tape (a punch, stop twice) is its own. */
#define PEAK_SHIFT 8          /* a peak a 256 pool samples: the lanes' waveforms (the owner, 2026-12-04) */
/* Blue is a weighted flywheel (the owner, 2026-12-02: "more dramatic and weighted"). Each detent kicks it by
 * PUSH_PER_DETENT; it slows by drag (push / 2^DRAG_SHIFT a frame, a time constant of about 1.4 s) plus a constant
 * friction (FRICTION a frame), so a fast spin (20 detents in 160 ms) carries the tape about 3 s and ramps down over
 * about 1.5 s, while one detent nudges it about 16 ms. Tuned by a model of these sums. */
#define PUSH_PER_DETENT 18000 /* Q16 a frame added per blue detent (about 0.27 of normal speed) */
#define PUSH_MAX (12 * UNITY)
#define DRAG_SHIFT 16
#define FRICTION 3            /* Q16 a frame, a frame */
#define WIND (8 * UNITY)      /* rewind and fast forward: eight times */
#define FILL_MAX 16           /* whole samples written per frame at most (a fast tape) */
#define SLIDE_STEP (BAR / 64u) /* shift + blue: a take moves a 64th (of a 4/4 bar at JIM_TAPE_BPM) a detent */
/* Stop runs the reels down (the owner, 2026-12-03: "like the weight of a vinyl deck"): the speed falls by a constant
 * amount a frame, as a platter's does against its friction, so from normal speed the tape comes to rest in 32768
 * frames (0.74 s) having moved on 16384 samples (0.37 s), the pitch falling all the way; twice the speed takes twice
 * as long. The sound fades below a quarter of normal speed as always (`motion`), so nothing clicks.
 * How long the reels run down: a setting (the owner, 2026-12-04: "tape inertia ... under settings -> tape"). The
 * speed's fall a frame for each choice; off stops at once. From normal speed: 0.19, 0.37, 0.5, 0.74, 1.49 s. */
#define INERTIAS 6
#define INERTIA_START 4
static const uint8_t inertia_decel[INERTIAS] = { 0, 8, 4, 3, 2, 1 };
static const char *const inertia_names[INERTIAS + 1] = { "off", "0.2 s", "0.4 s", "0.5 s", "0.75 s", "1.5 s", 0 };
static const char *const loop_end_names[3] = { "stops rec", "overdubs", 0 };
/* E191: a recording fades in over its first FADE samples and out over its last (linear, 2.9 ms), so its edges
 * meet the old audio without a step: a sound already playing when recording starts or stops doesn't pop. */
#define FADE_SHIFT 7
#define FADE (1u << FADE_SHIFT)
#define BREAK_SHIFT 13      /* break: the voice's speed falls by e every 8192 samples (about 190 ms) */

enum { STOPPED, PLAYING, RECORDING, ARMED, COUNTING };
/* The count-in (the owner, 2026-12-03: "Tape should have a count in mode"; the guide has none): with it on, record +
 * play counts a bar of the tempo's beats, clicking each, the tape still, and recording starts on the beat after,
 * exactly. Its beats are the clock's (the master tempo, so what is recorded lines up with the sequencers and the
 * metronome); with no clock, its own at JIM_TAPE_BPM from the press. The click is the metronome's when it is running
 * (it starts with play), else the tape's own, the same sound: a sine at C6 decaying in 7.5 ms, the bar's first an
 * octave up and louder. */
#define CLICK_FRAMES 1764u    /* 40 ms */
#define CLICK_DECAY 2141041050 /* 0.997 a frame, Q31 */
#define CLICK_LEVEL 0x20000000 /* a quarter; the first beat's half: the metronome's at its starting level */
enum { P_SCRUB, P_LOOP_END, P_SPEED, P_LEVEL, P_SLIDE, P_LOOP_START, P_STEPS, P_ZOOM };
/* Shift + orange zooms the lanes (the owner, 2026-12-04: where the tape's out level was, which went): how much tape they
 * show, right a step in, left out. */
#define ZOOMS 6
#define ZOOM_START 2
static const uint8_t zoom_seconds[ZOOMS] = { 32, 16, 8, 4, 2, 1 };
enum { TRICK_NONE, TRICK_BREAK, TRICK_REVERSE, TRICK_CHOP };
enum { WARN_NONE, WARN_FULL, WARN_TAKES, WARN_SLOW };
/* Issue #80, the pool reclaimed (pool_reclaim): asked (the main loop), measured (the audio path: a lower top proposed;
 * no recording opens till it is done), cleared (the main loop: the slots of the chunks above it emptied), taken. */
enum { RECLAIM_NONE, RECLAIM_ASKED, RECLAIM_MEASURED, RECLAIM_CLEARED };

/* The window (E303). A chunk of the pool: 65,536 samples (1.49 s) and after them its peaks, a byte a 256 samples: a
 * slot in the memory, and a file on the storage (E301: 128 KB is written in a 5.7 ms call and read 8 KB a pass). */
#define CHUNK_SHIFT 16
#define CHUNK (1u << CHUNK_SHIFT)
#define SLOT_SAMPLES (CHUNK + (CHUNK >> (PEAK_SHIFT + 1)))
#define SLOT_BYTES (SLOT_SAMPLES * 2u)
#define NO_SLOT 0xFFFFu     /* the map: the chunk isn't in the window */
#define SLOT_COMING 0xFFFEu /* nor yet: it is being fetched */
#define NO_REC 0x80000000u  /* rec_lo: no slot found for the recording yet (past any pool index) */
#define AWAY_PEAK 12u       /* the lanes draw a chunk that isn't here, and whose peaks aren't kept, as a thin band */
/* Issue #79: with a song, the peaks of a chunk out of the window are kept, coarser: COARSE a chunk (each the loudest
 * of 16 of its 256, 4,096 pool samples, 93 ms), for the first PEAK_CHUNKS chunks (50 minutes of pool; the tape holds
 * 48 at most). Taken from the slot when it is emptied; a chunk a take uses and that isn't kept is read once (wants). */
#define COARSE 16u
#define PEAK_CHUNKS 2048u
#define PEAK_BYTES (PEAK_CHUNKS * COARSE + PEAK_CHUNKS / 8u) /* the peaks, then a bit a chunk: kept */
#define PEAK_WANT 250u /* how far a chunk is wanted for its peaks alone: after everything the head wants */
struct window;

/* "erase tape" (its settings): ready, asked (pressed once), erased (issue #127) */
enum { ERASE_READY, ERASE_ASKED, ERASE_DONE };
#define ERASE_ASK_S 3u  /* seconds a press of "erase tape" waits for the second */
#define ERASE_DONE_S 2u /* seconds "erased" is shown */

typedef struct seg {
    uint32_t start, len; /* tape samples */
    int32_t base;        /* the pool index of tape sample p: base + p, or base - p if rev (wide: 2p) */
    uint16_t take;
    /* wide (E353): one side of a stereo pair's recording, the two interleaved in the pool (left, right, left...): tape
     * sample p is every other pool sample, base + 2p. 0 in every table written before it (the byte was padding) */
    uint8_t rev, wide;
} seg;

/* The history (issue #127; the owner, 2026-12-20: the tape steps "change tape speed" and "recorded track 2", never the
 * blue seek). A step is the eight tables as they were before it and after it, or the speed's two values: undoing it
 * puts the first back, doing it again the second. Made by the main loop (background) once the tables changed and
 * nothing records (a take, loop passes and all, one step), a slide's or the speed's turns once they rest. Kept in the
 * big memory, HIST_MAX at most; the audio a kept step's tables name is kept as the tables' own is (pool_reclaim, the
 * storage's chunks in use), till the step leaves the core's history (JIM_EVENT_HISTORY_GONE). */
#define HIST_MAX 50u
#define HIST_SETTLE (RATE * 6u / 10u) /* 0.6 s: as the core's parameter steps */
enum { HK_NONE, HK_TABLES, HK_SPEED };
enum { ED_NONE, ED_REC, ED_LIFT, ED_DROP, ED_SPLIT, ED_JOIN, ED_SLIDE };
typedef struct tables {
    uint8_t count[TRACKS];
    seg segs[TRACKS][SEGS];
} tables;
typedef struct hist_rec {
    uint16_t id;
    uint8_t kind;     /* HK_* */
    int8_t semis[2];  /* HK_SPEED: before, after */
    uint8_t pad[3];
    uint32_t need;    /* one past the last pool sample either table names */
    tables was[2];    /* HK_TABLES: before, after */
} hist_rec;

typedef struct cursor { /* what a track holds over [lo, hi): one segment's samples in one slot, or silence */
    uint32_t lo, hi;
    int32_t base;                /* the index from `pool` of tape sample p: base + p, or base - p if rev */
    uint8_t rev, silent, missing, shift; /* missing: silent because its chunk isn't in the window (E303); shift: the
                                          * segment's `wide` (E353): tape sample p is base + (p << shift) */
} cursor;

typedef struct table_file { /* E303: the tables as the storage has them (the unit's bytes: little-endian) */
    uint32_t magic, pool_used;
    uint16_t next_take;
    uint8_t clip_count, clip_multi;
    uint32_t clip_len;
    uint8_t count[TRACKS];
    seg segs[TRACKS][SEGS];
    seg clip[CLIP];
    uint8_t clip_track[CLIP];
} table_file;
#define TABLE_MAGIC 0x3150544Au /* "JTP1" */

typedef struct memo {
    int32_t speed;
    q15 rec;
    uint8_t set;
    int8_t semis;
} memo;

typedef struct tape_state {
    int16_t *pool;                /* the window's slots (E303) */
    uint32_t pool_len, pool_used; /* samples: the slots' in all (peaks counted); the pool's, used so far */
    uint32_t pos, frac;           /* the true head: a whole sample and a Q16 fraction */
    int32_t speed;                /* Q16: white's semitones, or shift + white's intervals, the last moved */
    int8_t semis;                 /* that speed in semitones (the owner, 2026-12-03: semitones, not multiples) */
    int32_t push;                 /* Q16, the blue encoder's push, decaying */
    int32_t coast;                /* Q16, the reels running down after stop (signed), falling to 0 */
    q15 rec_level;
    /* The owner (2026-12-03, the OP-1's way): on its page the live sound is heard at the record level, as it would be
     * recorded; elsewhere in full. The meter: the live sound after the record level, a decaying peak (16-bit). */
    uint8_t shown;
    int32_t meter;
    uint8_t transport, track, reverse, rec_down, stop_down, erase_ask, bounce, warn;
    /* the owner (2026-12-04): rec held while playing records until let go (`punch`); the loop's end stops a recording
     * unless `loop_dub` (shift + green's click: overdub on every pass, the OP-1's way); shift held lights the tracks
     * shift + lift takes (`shift`); `zoom` indexes zoom_seconds */
    uint8_t punch, loop_dub, shift, zoom;
    uint8_t inertia;              /* a setting: indexes inertia_decel */
    const jim_transport_service *ts; /* the transport service (ADR 0020): its requests; null: none (a test, alone) */
    const jim_transport_status *shared; /* its state, read each block (ADR 0012); null: none */
    uint32_t rate_posted;         /* the rate last asked for (0: none yet): another value in the state was set by others */
    uint8_t posted_running, posted_recording; /* what was last said of the transport */
    uint8_t seen_running, seen_recording;     /* the state's, at the last block: a change is someone else's ask */
    uint8_t cue_due;              /* the head jumped inside process(): LOCATE at the block's end */
    uint8_t *rec_peaks;           /* the peaks of the slot being recorded into: a byte a 256 samples, the loudest >> 7 */
    uint32_t flash;               /* frames left of the zoom's pop-up */
    uint32_t level_shown;         /* frames left of the record level's number by the meter, after it was turned */
    /* the count-in: on or off (green's click); while COUNTING, the beats to click before recording, the Q8 frames to
     * the next beat (0 or less: now; -1 after the key: worked out from the clock at the next block) */
    uint8_t count_in, count_left, count_beats, count_pending;
    int32_t count_q8, beat_q8;
    const jim_clock *clock;
    /* the click sounding */
    uint32_t click_phase, click_step, click_left, click_inc, click_accent_inc;
    q31 click_env;
    int8_t wind;                  /* -1 rewind, +1 fast forward, while left or right is held */
    uint8_t loop_on, loop_set;
    /* the owner (2026-12-04): shift + an arrow while playing round a loop moves it by its length when this pass ends;
     * until then the new place shows, faintly (`next_set`) */
    uint8_t next_set;
    uint32_t next_start, next_end;
    /* a loop point just put on a bar line: that bar's number flashes green (frames left; the bar, from 0) */
    uint32_t snap_flash, snap_bar;
    uint32_t loop_start, loop_end;
    /* the recording in progress: its samples are in the pool from rec_pool, not yet in the table */
    uint8_t rec_open, rec_rev;
    uint16_t rec_fade;            /* samples written since the recording began, up to FADE: its fade-in (E191) */
    uint32_t rec_start, rec_last, rec_pool;
    /* the voice (break, reverse, chop) */
    uint8_t trick;
    uint32_t vpos, vfrac, chop_start;
    int32_t vvel;
    /* memos 1 and 2: held, they replace speed and levels */
    memo memos[2];
    uint8_t memo_held;            /* bits */
    uint16_t next_take, slide_take;
    int32_t motion;               /* Q15: the sound follows the tape's motion, as a head's does (smoothed) */
    uint32_t end;                 /* one past the last sample any track holds */
    uint8_t count[TRACKS];
    seg segs[TRACKS][SEGS];
    cursor cur[TRACKS];
    uint8_t clip_count, clip_multi;
    uint32_t clip_len;
    seg clip[CLIP];
    uint8_t clip_track[CLIP];
    /* the tracks service's state (E285): the buffers a mixer is lent; null: none. Last: the fields above keep their
     * offsets, and handle_event its stack (276 bytes, the most a module's may take) */
    const jim_tracks_status *tracks;
    /* E303: the window. `slot_of`: the map, a chunk's slot; `pool_max`: one past the last pool index there can be;
     * `pool_top`: one past the last ever written (the audio path's word to the main loop); `win_gen`: the window's
     * count of changes this side has seen; `table_gen`: counts the tables' changes (the main loop keeps a copy on the
     * storage when it moves); `rec_lo`, `rec_at`: the chunk being recorded into, and its slot */
    struct window *win;
    uint16_t *slot_of;
    const jim_tracks_service *svc;
    uint32_t pool_max, pool_top, win_gen, table_gen, rec_lo, rec_at;
    /* the window's count of changes, the main loop's (here, not in the window: the audio path reads it every block,
     * and a stopped tape then touches no big memory, E304) */
    volatile uint32_t gen;
    /* the main loop's words to the audio path, taken when the window's count moves: `apply`: the table read from the
     * storage is ready; `halt`: the song went away (a computer has the files): stop. `loading`: no table yet */
    uint8_t loading, apply, halt;
    /* E353: the stereo pairs, bit p: tracks 2p + 1 and 2p + 2 (counted from 1) linked, the first left and the second
     * right; recording onto either records the live sound's two sides, and the edits act on both (tape.md) */
    uint8_t stereo;
    /* `rec_wide`: the open recording is a pair's, interleaved; `held`: the track keys held (T1-T4), so a key pressed
     * while its neighbour is held links them; `slide_take2`: the pair's second track's take a slide moves; the pair a
     * link changed and how long its pop-up shows; `any_wide`: a wide segment may be on the tape (set when one is
     * placed, cleared when the tape is empty), else playback reads every track the plain way */
    uint8_t rec_wide, held, link_pair, any_wide;
    uint16_t slide_take2, pad4;
    uint32_t link_flash;
    uint32_t erase_left; /* frames "erase tape" stays asked or shown erased (ERASE_*: the settings page) */
    /* issue #80: the pool's top brought down to what the tables use, so erased sound's room is recorded into again: a
     * handshake (RECLAIM_*) between the main loop and the audio path; `lower_to`: the top proposed; `reclaim_gen`:
     * the tables' count when last measured */
    uint8_t reclaim, reclaim_pad[3];
    uint32_t lower_to, reclaim_gen;
    /* issue #124: what a computer hears, when settings' "usb out" chooses the tape: track 2p + 1 left and 2p + 2 right
     * on pair p (counted from 1), as many pairs as it takes; or null */
    const jim_usb_out_status *usb_out;
    /* issue #78: its own folder (capability "storage"), where the stems go; null: none */
    const jim_storage_service *store;
    /* issue #127: the history service (null: none, and no steps kept); `hist_gen`: table_gen when last stepped or put
     * back; `quiet`: frames since a slide or the speed last moved; `hist_next`: the next step's id; `edit`, `edit_track`:
     * what changed the tables last (ED_*), for the step's name; `hist_fresh`: the tables begin again (a start, a song
     * read): taken as they are, no step; `hist_semis`: the speed as last stepped */
    const jim_history_service *history;
    uint32_t hist_gen, quiet;
    uint16_t hist_next;
    uint8_t edit, edit_track, hist_fresh;
    int8_t hist_semis;
    uint8_t hist_freed; /* a step left the history: the storage told again which chunks are used, the pool reclaimed */
} tape_state;

_Static_assert(sizeof(tape_state) <= JIM_TAPE_STATE_BYTES, "JIM_TAPE_STATE_BYTES is too small");

/* ---- the window (E303): what the main loop keeps of it, at the big memory's start ----
 *
 * The big memory: this, a record a slot, the map (a slot a chunk), with a song the table's buffer and the bitmap of
 * chunks in use, then the slots. Written by the main loop only (init, background), but the map, which the audio path
 * reads: an entry changes in one store, and `gen` moves after one is taken away, so the next block finds its cursors
 * again before it reads a slot whose chunk has gone. (The audio path interrupts the main loop, never the other way.) */
enum { W_RUN, W_WAIT, W_TABLE, W_APPLY };       /* with a song: waiting for it, the table asked for, the audio path to take it */
enum { OP_FETCH = 1, OP_KEEP, OP_COMMIT, OP_TABLE };
enum { SL_FREE, SL_COMING, SL_HERE };
#define TABLE_MAX 8192u
#define ASKS 16u                 /* requests the song lets wait */
#define AHEAD (20u * RATE)       /* the window reaches this far the way the tape runs */
#define BEHIND (8u * RATE)       /* and this far back */
#define BEHIND_COST 8u           /* what is behind counts as this much further (units of 2^14 samples, 0.37 s) */
#define NEAR 6u                  /* a chunk nearer than this is fetched first, in bigger steps */
#define RESERVE 3u               /* chunks ahead of the recording that have their slots */
#define COMING_MAX 2u            /* fetches asked at once: few, so the nearest stays next */
#define RETRY_PASSES 256u        /* after the storage refused: again in about two seconds */
#define COMMIT_PASSES 64u        /* the table at most twice a second */

typedef struct slot_info {
    uint16_t chunk;
    uint8_t state, busy; /* SL_*; busy: the storage is reading it (a keep asked) */
    uint8_t want, pad[3]; /* this pass: how far from the head it is wanted (0xFF: it isn't) */
    uint32_t stamp;      /* the pass it was last wanted in */
    uint32_t kept;       /* how many of its samples the storage has, or was asked to take */
} slot_info;

typedef struct ask_note {
    uint8_t op, pad;
    uint16_t slot;
    uint32_t was; /* a keep: what `kept` was, if it fails */
} ask_note;

typedef struct window {
    uint32_t slots, chunks;
    uint32_t info_at, map_at, table_at, used_at, slots_at; /* offsets into the big memory */
    uint8_t song, phase, pending, bad;
    uint8_t keeping, coming, committing, dirty;
    uint32_t pending_no, seen_done, pass, committed_gen, commit_gen, commit_pass, retry_pass;
    uint32_t final;          /* this pass: pool samples below it will never be written again */
    uint32_t best_d, best_k; /* this pass: the nearest chunk wanted that isn't here */
    uint32_t peaks_at, peaks_gen; /* issue #79: where the kept peaks are; the tables' count when none was missing */
    uint32_t stems_at;            /* issue #78: the stems' bounce (stems) */
    uint32_t hist_at, hist_n;     /* issue #127: the history: the tables as last stepped, then hist_n steps */
    ask_note pending_note, note[ASKS];
} window;

/* Issue #78 (the owner, 2026-12-18: "bounce tracks to stems", under settings -> tape): each track rendered whole,
 * as recorded (no level, no effects: the raw track, from the tape's start so the stems line up), into a WAV in the
 * tape's own folder, data/org.jimos.tape/track1.wav ... track8.wav, seen in disk mode; an empty track's old one
 * removed. The tables are copied when it starts, so what is bounced is the tape as it was then, whatever is played,
 * recorded or edited meanwhile; the pool's room isn't taken back (issue #80) till it ends, so nothing it reads is
 * recorded over. It reads through the window, wanting the chunk it needs next: at once with the tape stopped, after
 * everything the head wants while it runs. A piece of STEM_PIECE samples is rendered and handed to the storage, which
 * writes the file as it grows (jim_storage_open/append/close): main-loop work only. */
#define STEM_PIECE 4096u /* samples a piece: 8 KB, a request's most */
#define STEM_HEAD 44u
#define STEM_WANT_STOPPED 1u
#define STEM_WANT_RUNNING 100u /* after the head's wants (AHEAD is 53), before the peaks' */
enum { STEM_IDLE, STEM_OPEN, STEM_BODY, STEM_CLOSE, STEM_REMOVE, STEM_DROP };
enum { STEMS_READY, STEMS_TRACK1, STEMS_DONE = STEMS_TRACK1 + TRACKS, STEMS_FAILED };
typedef struct stems {
    uint8_t phase, track, asked, shown; /* STEM_*; the track; a request out; what the setting shows (STEMS_*) */
    uint8_t cancel, pad[3];
    uint32_t seen;      /* the storage's count of answers when the request went out */
    uint32_t pos, end;  /* tape samples: rendered so far, and the track's end */
    uint32_t have, at;  /* the piece: its samples, and its bytes taken */
    uint32_t seg;       /* the segment `pos` is in or before */
    uint32_t need;      /* the chunk the render waits for (NO_NEED: none) */
    uint8_t count[TRACKS];
    seg segs[TRACKS][SEGS];
    uint8_t head[STEM_HEAD];
    int16_t piece[STEM_PIECE];
} stems;
#define STEMS_BYTES ((uint32_t)sizeof(stems))
#define NO_NEED 0xFFFFFFFFu

static slot_info *slot_infos(const window *w)
{
    return (slot_info *)(void *)((uint8_t *)(uintptr_t)w + w->info_at);
}

/* Issue #127: the history's room in the big memory (window_init). */
#define TABLES_BYTES ((((uint32_t)sizeof(tables)) + 3u) & ~3u)

static tables *hist_base(const window *w) /* the tables as last stepped or put back */
{
    return (tables *)(void *)((uint8_t *)(uintptr_t)w + w->hist_at);
}

static hist_rec *hist_recs(const window *w)
{
    return (hist_rec *)(void *)((uint8_t *)(uintptr_t)w + w->hist_at + TABLES_BYTES);
}

static table_file *table_buffer(const tape_state *s)
{
    return (table_file *)(void *)((uint8_t *)s->win + s->win->table_at);
}

static JIM_COLD int storage_bad(const tape_state *s)
{
    return s->win && s->win->bad;
}

/* Issue #79: the kept peaks (with a song): COARSE a chunk, then the bit a chunk saying they are kept. */
static uint8_t *peaks_kept(const tape_state *s)
{
    return (uint8_t *)s->win + s->win->peaks_at;
}

/* Chunks k0 and after have no kept peaks (none yet, or recorded into again). */
static JIM_COLD void peaks_forget(tape_state *s, uint32_t k0)
{
    if (!s->win || !s->win->song) {
        return;
    }
    uint8_t *bits = peaks_kept(s) + PEAK_CHUNKS * COARSE;
    for (uint32_t k = k0; k < PEAK_CHUNKS; k++) {
        bits[k >> 3] &= (uint8_t)~(1u << (k & 7u));
    }
    s->win->peaks_gen = s->table_gen - 1u; /* the wants look again */
}

/* Slot v's chunk's peaks kept, coarser, before it leaves the window. */
static JIM_COLD void peaks_keep(tape_state *s, uint32_t v)
{
    const uint32_t k = slot_infos(s->win)[v].chunk;
    if (!s->win->song || k >= PEAK_CHUNKS) {
        return;
    }
    const uint8_t *fine = (const uint8_t *)&s->pool[v * SLOT_SAMPLES + CHUNK];
    uint8_t *c = peaks_kept(s) + k * COARSE;
    for (uint32_t j = 0; j < COARSE; j++) {
        unsigned most = 0;
        for (uint32_t i = 0; i < (CHUNK >> PEAK_SHIFT) / COARSE; i++) {
            const unsigned v8 = fine[j * ((CHUNK >> PEAK_SHIFT) / COARSE) + i];
            most = v8 > most ? v8 : most;
        }
        c[j] = (uint8_t)most;
    }
    peaks_kept(s)[PEAK_CHUNKS * COARSE + (k >> 3)] |= (uint8_t)(1u << (k & 7u));
}

static JIM_COLD void window_init(tape_state *s, uint8_t *bulk, uint32_t bytes)
{
    window *w = (window *)(void *)bulk;
    const jim_tracks_service *tr = s->svc;
    const int song = tr && tr->song && tr->fetch && tr->keep && tr->commit && tr->table;
    const uint32_t head = ((uint32_t)sizeof(window) + 31u) & ~31u;
    /* issue #127: with the history service, as many steps as a sixteenth of the memory holds, HIST_MAX at most (the
     * unit's: all 50, 410 KB); fewer than two, none */
    uint32_t hist_n = s->history && bulk ? (bytes >> 4) / (uint32_t)sizeof(hist_rec) : 0u;
    hist_n = hist_n > HIST_MAX ? HIST_MAX : hist_n < 2u ? 0u : hist_n;
    const uint32_t hist_bytes = hist_n ? TABLES_BYTES + hist_n * (uint32_t)sizeof(hist_rec) : 0u;
    const uint32_t fixed = head + 64u + STEMS_BYTES + hist_bytes +
                           (song ? JIM_SONG_CHUNKS * 2u + TABLE_MAX + JIM_SONG_CHUNKS / 8u + PEAK_BYTES : 0u);
    uint32_t slots = bulk && bytes > fixed ? (bytes - fixed) / (SLOT_BYTES + (uint32_t)sizeof(slot_info) + 2u) : 0u;
    slots = slots > 0x7FFFu ? 0x7FFFu : slots;
    s->win = 0;
    s->pool = 0;
    s->pool_len = s->pool_max = 0;
    s->rec_lo = NO_REC;
    s->apply = s->halt = s->loading = 0;
    s->reclaim = RECLAIM_NONE;
    s->reclaim_gen = 0;
    if (slots < 2u) {
        return; /* no memory to speak of: the live sound passes */
    }
    for (uint32_t i = 0; i < head; i++) {
        bulk[i] = 0;
    }
    /* a count this state hasn't seen, whatever it held before (a module put again in a state not cleared): the audio
     * path finds its cursors again at its next block, and takes the table when it comes */
    s->gen = s->win_gen + 1u;
    w->slots = slots;
    w->chunks = song ? JIM_SONG_CHUNKS : slots;
    w->info_at = head;
    w->map_at = w->info_at + slots * (uint32_t)sizeof(slot_info);
    w->table_at = (w->map_at + w->chunks * 2u + 3u) & ~3u;
    w->used_at = w->table_at + (song ? TABLE_MAX : 0u);
    w->peaks_at = w->used_at + (song ? JIM_SONG_CHUNKS / 8u : 0u);
    w->stems_at = (w->peaks_at + (song ? PEAK_BYTES : 0u) + 3u) & ~3u;
    w->hist_at = (w->stems_at + STEMS_BYTES + 3u) & ~3u;
    w->hist_n = hist_n;
    w->slots_at = (w->hist_at + hist_bytes + 31u) & ~31u;
    for (uint32_t i = 0; i < hist_n; i++) { /* issue #127: no step kept; the tape as it starts, empty */
        hist_recs(w)[i].kind = HK_NONE;
    }
    for (unsigned t = 0; hist_n && t < TRACKS; t++) {
        hist_base(w)->count[t] = 0;
    }
    s->hist_gen = s->table_gen;
    s->hist_semis = s->semis;
    s->hist_fresh = (uint8_t)song; /* with a song: the tables it holds, once read */
    for (uint32_t i = 0; i < (uint32_t)offsetof(stems, count); i++) { /* issue #78: none running */
        bulk[w->stems_at + i] = 0;
    }
    w->song = (uint8_t)song;
    w->phase = song ? W_WAIT : W_RUN;
    s->slot_of = (uint16_t *)(void *)(bulk + w->map_at);
    for (uint32_t i = 0; i < w->chunks; i++) { /* without a song every chunk has its slot, for good */
        s->slot_of[i] = (uint16_t)(song ? NO_SLOT : i);
    }
    slot_info *in = slot_infos(w);
    for (uint32_t i = 0; i < slots; i++) {
        in[i] = (slot_info){ (uint16_t)(song ? NO_SLOT : i), song ? SL_FREE : SL_HERE, 0, 0xFF, { 0, 0, 0 }, 0, 0 };
    }
    s->win = w;
    s->pool = (int16_t *)(void *)(bulk + w->slots_at);
    s->pool_len = slots * SLOT_SAMPLES;
    s->pool_max = w->chunks << CHUNK_SHIFT;
    s->loading = (uint8_t)song; /* until the storage's table is read */
    peaks_forget(s, 0);
}

/* The speed in semitones (the owner, 2026-12-03: "in semitones not multiples"): white a semitone a detent, an octave
 * either way; shift + white the guide's "fixed steps" (8.10), as intervals: octave, fifth and fourth either way. */
#define SEMIS 12
static const char *const semitone_names[2 * SEMIS + 2] = {
    "-12 st", "-11 st", "-10 st", "-9 st", "-8 st", "-7 st", "-6 st", "-5 st", "-4 st", "-3 st", "-2 st", "-1 st", "0 st",
    "+1 st", "+2 st", "+3 st", "+4 st", "+5 st", "+6 st", "+7 st", "+8 st", "+9 st", "+10 st", "+11 st", "+12 st", 0,
};
static const int8_t steps[7] = { -12, -7, -5, 0, 5, 7, 12 };

static JIM_COLD void init(void *state, const jim_module_config *config)
{
    tape_state *s = state;
    s->svc = config->tracks;
    s->history = config->history; /* issue #127: before the window, which keeps the steps */
    window_init(s, config->bulk, config->bulk ? config->bulk_bytes : 0u);
    s->speed = UNITY;
    s->rec_level = Q15_MAX; /* what is heard is what is recorded */
    s->zoom = ZOOM_START;
    s->inertia = INERTIA_START;
    s->ts = config->transport;
    s->tracks = config->tracks ? config->tracks->state : 0;
    s->usb_out = config->usb_out ? config->usb_out->state : 0;
    s->store = config->storage;
    s->shared = s->ts ? s->ts->state : 0;
    s->next_take = 1;
    s->loop_start = 0;
    s->loop_end = BAR;
    s->clock = s->shared ? &s->shared->clock : 0;
    s->click_inc = jim_note_to_increment(84); /* C6 */
    s->click_accent_inc = jim_note_to_increment(96);
}

/* ---- the grid ---- */

/* Where the clock's tick `tick` starts, in Q8 frames from the tape's start (as the host's jim_clock_locate counts):
 * tick x its length in two parts, nothing past 2^32 for a tick within the tape. */
static uint32_t tick_q8(uint32_t tick, uint32_t length)
{
    return tick * (length >> 8) + ((tick * (length & 0xFFu)) >> 8);
}

static void effective(const tape_state *s, int32_t *speed, q15 *rec, int *semis);

/* The grid's tick in tape samples (Q16): the tempo's at rate 1, so the bars stay on the audio they were recorded
 * against whatever the speed (the clock runs at the tempo times the speed: the state's grid_q16). 0: no state. */
static uint32_t tick_len(const tape_state *s)
{
    return s->shared ? s->shared->grid_q16 : 0u;
}

/* A beat's length in tape samples (whole: for the loop's steps and the jumps; the lanes draw each beat where tick_q8
 * puts it): the clock's, else JIM_TAPE_BPM's. */
static uint32_t beat_len(const tape_state *s)
{
    const uint32_t t = tick_len(s);
    return t ? (tick_q8(JIM_PPQN, t) + 128u) >> 8 : BAR / 4u;
}

static uint32_t beats_per_bar(const tape_state *s)
{
    const jim_clock *c = s->clock;
    return c && c->beats_per_bar >= 1u && c->beats_per_bar <= 16u ? c->beats_per_bar : 4u;
}

static uint32_t bar_len(const tape_state *s)
{
    return beat_len(s) * beats_per_bar(s);
}

static uint32_t step_len(const tape_state *s)
{
    return beat_len(s) / 4u;
}

/* The head is where it will be at the next block's first frame: the clock goes there (beat 1: the tape's start), in
 * frames as recorded (a locate counts on the grid, whatever the speed). */
static void cue(tape_state *s)
{
    (void)jim_transport_locate(s->ts, (uint32_t)s->pos);
}

/* ---- the tables ---- */

static uint32_t seg_end(const seg *g)
{
    return g->start + g->len;
}

/* E353: whether track t is half of a linked stereo pair. */
static int linked(const tape_state *s, unsigned t)
{
    return (s->stereo >> (t >> 1)) & 1u;
}

/* The tracks an edit of the selected track acts on, [*first, *last]: it, or both of its linked pair. */
static void edit_tracks(const tape_state *s, unsigned *first, unsigned *last)
{
    const unsigned t = s->track < TRACKS ? s->track : 0u;
    *first = linked(s, t) ? t & ~1u : t;
    *last = linked(s, t) ? *first + 1u : t;
}

/* The lowest pool index of segment g's samples under the tape's [a, b) (inside it), and how many pool samples the
 * stretch spans from there (wide: every other one, E353). */
static uint32_t seg_pool_lo(const seg *g, uint32_t a, uint32_t b)
{
    return (uint32_t)(g->rev ? g->base - (int32_t)((b - 1u) << g->wide) : g->base + (int32_t)(a << g->wide));
}

static uint32_t seg_pool_span(const seg *g, uint32_t a, uint32_t b)
{
    return ((b - a - 1u) << g->wide) + 1u;
}

static void invalidate(tape_state *s, unsigned t)
{
    s->cur[t].lo = s->cur[t].hi = 0;
}

static void update_end(tape_state *s)
{
    uint32_t end = 0;
    for (unsigned t = 0; t < TRACKS; t++) {
        if (s->count[t] && seg_end(&s->segs[t][s->count[t] - 1u]) > end) {
            end = seg_end(&s->segs[t][s->count[t] - 1u]);
        }
    }
    s->end = end;
    if (!end) {
        s->any_wide = 0; /* an empty tape: no wide segment */
    }
}

static void seg_insert(tape_state *s, unsigned t, unsigned at, const seg *g)
{
    s->table_gen++;
    for (unsigned i = s->count[t]; i > at; i--) {
        s->segs[t][i] = s->segs[t][i - 1u];
    }
    s->segs[t][at] = *g;
    s->count[t]++;
}

static void seg_remove(tape_state *s, unsigned t, unsigned at)
{
    s->table_gen++;
    for (unsigned i = at; i + 1u < s->count[t]; i++) {
        s->segs[t][i] = s->segs[t][i + 1u];
    }
    s->count[t]--;
}

/* Moves g to start at `start`, its samples with it (a slide, a drop, the clipboard). A cut sets start and len and
 * keeps base. */
static void seg_move(seg *g, uint32_t start)
{
    const int32_t delta = ((int32_t)start - (int32_t)g->start) * (g->wide ? 2 : 1);
    g->base += g->rev ? delta : -delta;
    g->start = start;
}

/* Clears [a, b) on track t, cutting segments that cross its edges. 0, or -1 if the table has no room for a cut. */
static int carve(tape_state *s, unsigned t, uint32_t a, uint32_t b)
{
    s->table_gen++;
    for (unsigned i = 0; i < s->count[t]; i++) {
        seg *g = &s->segs[t][i];
        if (g->start < a && seg_end(g) > b) { /* across both: in two (a cut keeps `base`: the samples stay put) */
            if (s->count[t] >= SEGS) {
                return -1;
            }
            seg right = *g;
            right.start = b;
            right.len = seg_end(g) - b;
            g->len = a - g->start;
            seg_insert(s, t, i + 1u, &right);
            invalidate(s, t);
            return 0;
        }
    }
    for (unsigned i = 0; i < s->count[t];) {
        seg *g = &s->segs[t][i];
        const uint32_t e = seg_end(g);
        if (e <= a || g->start >= b) {
            i++;
        } else if (g->start >= a && e <= b) {
            seg_remove(s, t, i);
        } else if (g->start < a) {
            g->len = a - g->start;
            i++;
        } else {
            g->start = b;
            g->len = e - b;
            i++;
        }
    }
    invalidate(s, t);
    return 0;
}

/* Where g goes in track t's sorted table. */
static unsigned slot_for(const tape_state *s, unsigned t, uint32_t start)
{
    unsigned i = 0;
    while (i < s->count[t] && s->segs[t][i].start < start) {
        i++;
    }
    return i;
}

/* The take under tape position p on track t: inside one of its segments or a gap inside it, or else just off one of
 * its ends (where the head stops after recording it: one past its end, or one before its start backwards). 0 if
 * none. */
static uint16_t take_at(const tape_state *s, unsigned t, uint32_t p)
{
    const unsigned count = s->count[t];
    for (unsigned i = 0; i < count; i++) {
        const seg *g = &s->segs[t][i];
        if (seg_end(g) > p) {
            if (g->start <= p) {
                return g->take;
            }
            if (i > 0 && s->segs[t][i - 1u].take == g->take) {
                return g->take;
            }
            if (i > 0 && seg_end(&s->segs[t][i - 1u]) == p) {
                return s->segs[t][i - 1u].take;
            }
            return g->start == p + 1u ? g->take : 0;
        }
    }
    return count && seg_end(&s->segs[t][count - 1u]) == p ? s->segs[t][count - 1u].take : 0;
}

/* A take's segments: [*first, *last]. 0 if it isn't on the track. */
static int take_range(const tape_state *s, unsigned t, uint16_t take, unsigned *first, unsigned *last)
{
    int found = 0;
    for (unsigned i = 0; i < s->count[t]; i++) {
        if (s->segs[t][i].take == take) {
            if (!found) {
                *first = i;
            }
            *last = i;
            found = 1;
        }
    }
    return found;
}

static void relabel(tape_state *s, unsigned t, uint16_t from, uint16_t to, uint32_t at_or_after)
{
    s->table_gen++;
    for (unsigned i = 0; i < s->count[t]; i++) {
        if (s->segs[t][i].take == from && s->segs[t][i].start >= at_or_after) {
            s->segs[t][i].take = to;
        }
    }
}

/* After a carve put something new in [a, b): a take left with segments on both sides of it is two takes now. */
static void split_around(tape_state *s, unsigned t, uint32_t a, uint32_t b)
{
    for (unsigned i = 0; i < s->count[t]; i++) {
        const seg *g = &s->segs[t][i];
        if (seg_end(g) <= a) {
            for (unsigned j = i + 1u; j < s->count[t]; j++) {
                if (s->segs[t][j].start >= b && s->segs[t][j].take == g->take) {
                    relabel(s, t, g->take, s->next_take++, b);
                    break;
                }
            }
        }
    }
}

/* Puts g on track t over whatever is there. With `merge`, every take it overlaps joins its take (recording); else
 * it is a take of its own (drop). -1 if the table is full. */
static int place(tape_state *s, unsigned t, seg g, int merge)
{
    const uint32_t a = g.start, b = seg_end(&g);
    if (s->count[t] + 2u > SEGS) {
        return -1;
    }
    if (merge) {
        uint16_t into = 0;
        for (unsigned i = 0; i < s->count[t]; i++) { /* the takes whose span meets [a, b) */
            const seg *h = &s->segs[t][i];
            uint16_t take = h->take;
            unsigned f = 0, l = 0;
            take_range(s, t, take, &f, &l);
            if (seg_end(&s->segs[t][l]) > a && s->segs[t][f].start < b) {
                if (!into) {
                    into = take;
                } else if (take != into) {
                    relabel(s, t, take, into, 0);
                }
            }
        }
        g.take = into ? into : s->next_take++;
    }
    if (carve(s, t, a, b)) {
        return -1;
    }
    s->any_wide |= g.wide;
    if (!merge) {
        split_around(s, t, a, b);
    }
    seg_insert(s, t, slot_for(s, t, a), &g);
    invalidate(s, t);
    update_end(s);
    return 0;
}

/* ---- reading ---- */

static void seek(tape_state *s, unsigned t, uint32_t p)
{
    cursor *c = &s->cur[t];
    uint32_t lo = 0;
    for (unsigned i = 0; i < s->count[t]; i++) {
        const seg *g = &s->segs[t][i];
        if (seg_end(g) > p) {
            if (g->start <= p) {
                /* E303: the part of the segment whose samples are in p's chunk of the pool: in one slot of the
                 * window, or not here. `pa`: the tape sample of the chunk's first (reversed: its last) */
                /* E353: a wide segment's sample p is pool sample base + 2p, so a chunk holds half as many of them,
                 * from the first whose index is in it (rounded up) */
                const unsigned w = g->wide;
                const uint32_t q = (uint32_t)(g->rev ? g->base - (int32_t)(p << w) : g->base + (int32_t)(p << w));
                const uint32_t first = q & ~(CHUNK - 1u);
                /* (reversed: from the chunk's last index, q | 0xFFFF: no constant a module's check takes for an
                 * address in the processor's registers, as -65535 in a pointer register is) */
                const int32_t pa = (g->rev ? g->base - (int32_t)(q | (CHUNK - 1u)) + (int32_t)w
                                           : (int32_t)first - g->base + (int32_t)w) >> w;
                const uint32_t slot = q < s->pool_max ? s->slot_of[q >> CHUNK_SHIFT] : NO_SLOT;
                const int32_t in_chunk = (int32_t)(CHUNK >> w);
                c->lo = pa > (int32_t)g->start ? (uint32_t)pa : g->start;
                c->hi = (uint32_t)(pa + in_chunk) < seg_end(g) ? (uint32_t)(pa + in_chunk) : seg_end(g);
                c->base = (int32_t)((uint32_t)g->base + slot * SLOT_SAMPLES - first);
                c->rev = g->rev;
                c->shift = (uint8_t)w;
                c->silent = c->missing = slot >= SLOT_COMING;
                return;
            }
            c->lo = lo;
            c->hi = g->start;
            c->silent = 1;
            c->missing = 0;
            return;
        }
        lo = seg_end(g);
    }
    c->lo = lo;
    c->hi = 0xFFFFFFFFu;
    c->silent = 1;
    c->missing = 0;
}

/* E303: where the pool's sample q is in the memory; null: its chunk isn't in the window. */
static int16_t *pool_at(const tape_state *s, uint32_t q)
{
    const uint32_t slot = q < s->pool_max ? s->slot_of[q >> CHUNK_SHIFT] : NO_SLOT;
    return slot >= SLOT_COMING ? 0 : &s->pool[slot * SLOT_SAMPLES + (q & (CHUNK - 1u))];
}

/* The slot the pool's sample q is recorded into. 0, or -1: none here (the main loop gives the chunks ahead of the
 * recording their slots; it has none left while the storage is behind). */
static int rec_seek(tape_state *s, uint32_t q)
{
    const uint32_t slot = q < s->pool_max ? s->slot_of[q >> CHUNK_SHIFT] : NO_SLOT;
    if (slot >= SLOT_COMING) {
        return -1;
    }
    s->rec_lo = q & ~(CHUNK - 1u);
    s->rec_at = slot * SLOT_SAMPLES - s->rec_lo;
    s->rec_peaks = (uint8_t *)&s->pool[slot * SLOT_SAMPLES + CHUNK];
    return 0;
}

JIM_INLINE int32_t sample(tape_state *s, unsigned t, uint32_t p)
{
    const cursor *c = &s->cur[t];
    if (p - c->lo >= c->hi - c->lo) {
        seek(s, t, p);
    }
    const int32_t d = (int32_t)(p << c->shift);
    const uint32_t at = (uint32_t)(c->rev ? c->base - d : c->base + d);
    return c->silent || at >= s->pool_len ? 0 : s->pool[at]; /* never outside the pool, whatever the table says */
}

/* The same where no segment is wide (`any_wide` clear): every cursor's shift is 0 (E353: the plain playback's). */
JIM_INLINE int32_t sample_plain(tape_state *s, unsigned t, uint32_t p)
{
    const cursor *c = &s->cur[t];
    if (p - c->lo >= c->hi - c->lo) {
        seek(s, t, p);
    }
    const uint32_t at = (uint32_t)(c->rev ? c->base - (int32_t)p : c->base + (int32_t)p);
    return c->silent || at >= s->pool_len ? 0 : s->pool[at];
}

/* ---- recording ---- */

/* E191: the open recording's segment into the track's table. `ending`: the recording ends here (stop, a punch
 * let go, the loop's end, a jump, the pool full), so what it added fades out over its last FADE samples, as it faded
 * in over its first (rec_moved): the take's edges join the old audio exactly, with no step to click. Not ending (the
 * tape turned round, a pass of a loop overdub): the input goes on into the next segment, unfaded. The old audio is
 * read where the recording lies (the table doesn't hold it yet): each sample becomes old + (written - old) x k / FADE,
 * k counted from 0 at the last sample written. */
/* The first track recorded onto: the selected one, or the left of its pair while the recording is a pair's (E353). */
static unsigned rec_track(const tape_state *s)
{
    return s->rec_wide ? s->track & ~1u : s->track;
}

static void rec_close(tape_state *s, int ending)
{
    if (ending) {
        s->rec_fade = 0; /* the next recording fades in again */
    }
    if (!s->rec_open) {
        return;
    }
    s->rec_open = 0;
    /* E353: a pair's recording is the two sides interleaved, left on even pool samples, right on odd: a segment on
     * each track, every other sample (`wide`) */
    const unsigned w = s->rec_wide, t0 = rec_track(s);
    const uint32_t n = (s->rec_rev ? s->rec_start - s->rec_last : s->rec_last - s->rec_start) + 1u;
    for (uint32_t k = 0; ending && k < n && k < FADE; k++) {
        const uint32_t p = s->rec_rev ? s->rec_last + k : s->rec_last - k;
        for (unsigned side = 0; side <= w; side++) {
            int16_t *at = pool_at(s, s->rec_pool + ((s->rec_rev ? s->rec_start - p : p - s->rec_start) << w) + side);
            const int32_t old = sample(s, t0 + side, p);
            if (at) { /* (its slot is still here: the main loop keeps a chunk only once nothing will write it again) */
                *at = (int16_t)(old + (((*at - old) * (int32_t)k) >> FADE_SHIFT)); /* between old and *at: no overflow */
            }
        }
    }
    seg g = { s->rec_rev ? s->rec_last : s->rec_start, n,
              s->rec_rev ? (int32_t)(s->rec_pool + (s->rec_start << w)) : (int32_t)s->rec_pool - (int32_t)(s->rec_start << w),
              0, s->rec_rev, (uint8_t)w };
    s->pool_used = s->rec_pool + (n << w);
    s->edit = ED_REC; /* issue #127: the step's name, "record 3" (a pair's "record 3+4") */
    s->edit_track = (uint8_t)(t0 | (w ? 0x80u : 0u));
    for (unsigned side = 0; side <= w; side++) {
        if (place(s, t0 + side, g, 1)) {
            s->warn = WARN_TAKES; /* the table is full: this recording is lost */
        }
        g.base++; /* the right: the odd samples */
    }
}

static void rec_commit(tape_state *s)
{
    rec_close(s, 1);
}

/* Writes the input at tape sample p (old audio + x) into the open recording. 0; -1 when the pool is full; -2 when
 * the window hasn't what it takes (E303): no slot for the pool's next chunk, or the old sound under the head isn't
 * here, and nothing is ever recorded over sound that wasn't heard. */
/* A sample written at pool index q of the recording's slot, and its peak. */
JIM_INLINE void rec_put(tape_state *s, uint32_t q, int32_t v)
{
    const int16_t w = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
    s->pool[q + s->rec_at] = w;
    uint8_t *peak = &s->rec_peaks[(q & (CHUNK - 1u)) >> PEAK_SHIFT]; /* the pool is only ever appended to: peaks only grow */
    const uint32_t m = (uint32_t)(w < 0 ? -w : w) >> 7;
    if (m > *peak) {
        *peak = (uint8_t)(m > 255u ? 255u : m);
    }
}

/* Writes the input at tape sample p (old audio + x; a pair's recording: + xr on its right, E353) into the open
 * recording. 0; -1 when the pool is full; -2 when the window hasn't what it takes (E303): no slot for the pool's next
 * chunk, or the old sound under the head isn't here, and nothing is ever recorded over sound that wasn't heard. */
static int rec_write(tape_state *s, uint32_t p, int32_t x, int32_t xr)
{
    const unsigned w = s->rec_wide, t0 = rec_track(s);
    const uint32_t q = s->rec_pool + ((s->rec_rev ? s->rec_start - p : p - s->rec_start) << w);
    if (q + w >= s->pool_max) {
        return -1;
    }
    if (q - s->rec_lo >= CHUNK && rec_seek(s, q)) { /* (a pair's two samples share a chunk: q is even) */
        return -2;
    }
    const int32_t v = sample(s, t0, p) + x;
    if (s->cur[t0].missing) {
        return -2;
    }
    if (w) {
        const int32_t vr = sample(s, t0 + 1u, p) + xr;
        if (s->cur[t0 + 1u].missing) {
            return -2;
        }
        rec_put(s, q + 1u, vr);
    }
    rec_put(s, q, v);
    if (q + w >= s->pool_top) {
        s->pool_top = q + w + 1u;
    }
    if (s->rec_rev ? p < s->rec_last : p > s->rec_last) {
        s->rec_last = p;
    }
    return 0;
}

/* Recording, the head moving from `from` to `to` (`rev`: backwards): the input goes to the sample under the head
 * and every sample the head crosses before reaching `to`, which the next frame writes. */
/* `wide`: onto the selected track's linked pair, x its left and xr its right (E353). */
static void rec_moved(tape_state *s, int32_t from, int32_t to, int rev, int32_t x, int32_t xr, unsigned wide)
{
    if (s->rec_open && (rev != s->rec_rev || wide != s->rec_wide)) {
        rec_close(s, 0); /* the tape turned round: a new segment the other way, the input going on */
    }
    if (!s->rec_open) {
        const unsigned t0 = wide ? s->track & ~1u : s->track;
        if (s->count[t0] + 2u > SEGS || (wide && s->count[t0 + 1u] + 2u > SEGS)) {
            s->warn = WARN_TAKES;
            return;
        }
        const uint32_t at = (s->pool_used + wide) & ~wide; /* a pair's from an even index: both sides in one chunk */
        if (at >= s->pool_max) {
            s->warn = WARN_FULL;
            return;
        }
        /* E303: the recording starts once the window has its first slot and the sound under the head (a moment after
         * a jump; until then nothing is written and the warning says why) */
        (void)sample(s, t0, (uint32_t)from);
        int missing = s->cur[t0].missing;
        if (wide) {
            (void)sample(s, t0 + 1u, (uint32_t)from);
            missing |= s->cur[t0 + 1u].missing;
        }
        if (s->loading || s->reclaim >= RECLAIM_MEASURED || missing || rec_seek(s, at)) {
            s->warn = WARN_SLOW;
            return;
        }
        if (s->warn == WARN_SLOW) {
            s->warn = WARN_NONE;
        }
        s->rec_open = 1;
        s->rec_wide = (uint8_t)wide;
        s->rec_rev = (uint8_t)rev;
        s->rec_start = (uint32_t)from;
        s->rec_last = (uint32_t)from;
        s->rec_pool = at;
    }
    /* E191: the input fades in over the recording's first FADE frames, so a sound already playing (a held
     * note, the line in) doesn't start the take with a step: the pop the owner heard */
    if (s->rec_fade < FADE) {
        x = (x * (int32_t)s->rec_fade) >> FADE_SHIFT;
        xr = (xr * (int32_t)s->rec_fade) >> FADE_SHIFT;
        s->rec_fade++;
    }
    int32_t p = from; /* the sample under the head, then those crossed before `to` (signed: `to` may be -1) */
    for (int n = 0; n < FILL_MAX; n++) {
        const int refused = rec_write(s, (uint32_t)p, x, xr);
        if (refused) {
            rec_commit(s);
            s->transport = s->transport == ARMED ? STOPPED : PLAYING;
            s->warn = refused == -1 ? WARN_FULL : WARN_SLOW;
            return;
        }
        p += rev ? -1 : 1;
        if (rev ? p <= to : p >= to) {
            break;
        }
    }
}

/* ---- the controls ---- */

static int recording(const tape_state *s)
{
    return s->transport == RECORDING || s->transport == ARMED;
}

static void stop_recording(tape_state *s)
{
    rec_commit(s);
}

static uint32_t clamp_pos(int32_t p)
{
    return p < 0 ? 0u : (uint32_t)p >= TAPE_LEN ? TAPE_LEN - 1u : (uint32_t)p;
}

static int rolling(const tape_state *s)
{
    return s->transport == PLAYING || s->transport == RECORDING;
}

static void jump(tape_state *s, uint32_t p)
{
    stop_recording(s);
    s->pos = p;
    s->frac = 0;
    s->push = 0;
    s->coast = 0;
    if (rolling(s)) {
        cue(s);
    }
}


/* Lift: the take under the head, or looping the region between the loop points; with shift (`all`) on all eight
 * tracks, which shift held lights (the owner, 2026-12-04); drop puts each back on its own track. A linked pair's
 * (E353): both of its tracks, dropped back onto a pair. `clip_multi`: 0 one track, 1 all, 2 a pair. */
#define CLIP_PAIR 2u
static void lift(tape_state *s, int all)
{
    unsigned first_t, last_t;
    edit_tracks(s, &first_t, &last_t);
    first_t = all ? 0u : first_t;
    last_t = all ? TRACKS - 1u : last_t;
    const uint8_t multi = all ? 1u : last_t > first_t ? CLIP_PAIR : 0u;
    s->table_gen++;
    if (s->loop_on && s->loop_end > s->loop_start) { /* looping: the region between the loop points */
        s->clip_count = 0;
        s->clip_multi = multi;
        s->clip_len = s->loop_end - s->loop_start;
        for (unsigned t = first_t; t <= last_t; t++) {
            for (unsigned i = 0; i < s->count[t]; i++) {
                seg g = s->segs[t][i];
                const uint32_t a = g.start > s->loop_start ? g.start : s->loop_start;
                const uint32_t b = seg_end(&g) < s->loop_end ? seg_end(&g) : s->loop_end;
                if (a < b && s->clip_count < CLIP) {
                    g.start = a; /* cut to [a, b), then moved to where it is in the clipboard */
                    g.len = b - a;
                    seg_move(&g, a - s->loop_start);
                    s->clip[s->clip_count] = g;
                    s->clip_track[s->clip_count++] = (uint8_t)(t - first_t);
                }
            }
            if (carve(s, t, s->loop_start, s->loop_end)) {
                s->warn = WARN_TAKES;
            }
            split_around(s, t, s->loop_start, s->loop_end);
        }
        update_end(s);
        return;
    }
    /* the take under the head; on all tracks with shift */
    uint32_t origin = 0xFFFFFFFFu, end = 0;
    for (unsigned t = first_t; t <= last_t; t++) {
        unsigned f, l;
        const uint16_t take = take_at(s, t, s->pos);
        if (take && take_range(s, t, take, &f, &l)) {
            origin = s->segs[t][f].start < origin ? s->segs[t][f].start : origin;
            end = seg_end(&s->segs[t][l]) > end ? seg_end(&s->segs[t][l]) : end;
        }
    }
    if (origin == 0xFFFFFFFFu) {
        return; /* nothing under the head: the clipboard keeps what it has */
    }
    s->clip_count = 0;
    s->clip_multi = multi;
    s->clip_len = end - origin;
    for (unsigned t = first_t; t <= last_t; t++) {
        unsigned f, l;
        const uint16_t take = take_at(s, t, s->pos);
        if (!take || !take_range(s, t, take, &f, &l)) {
            continue;
        }
        for (unsigned i = f; i <= l && s->clip_count < CLIP; i++) {
            seg g = s->segs[t][i];
            seg_move(&g, g.start - origin);
            s->clip[s->clip_count] = g;
            s->clip_track[s->clip_count++] = (uint8_t)(t - first_t);
        }
        for (unsigned n = l - f + 1u; n; n--) {
            seg_remove(s, t, f);
        }
        invalidate(s, t);
    }
    update_end(s);
}

static void drop(tape_state *s)
{
    if (!s->clip_count) {
        return;
    }
    stop_recording(s);
    uint16_t takes[TRACKS] = { 0 };
    unsigned e0, e1;
    edit_tracks(s, &e0, &e1);
    for (unsigned i = 0; i < s->clip_count; i++) {
        /* all tracks' back onto each; a pair's onto the selected track's pair (E353); one track's onto the selected
         * track, or both of its linked pair */
        unsigned t0 = e0, t1 = e1;
        if (s->clip_multi == 1u) {
            t0 = t1 = s->clip_track[i] % TRACKS;
        } else if (s->clip_multi == CLIP_PAIR) {
            t0 = t1 = ((s->track & ~1u) + s->clip_track[i]) % TRACKS;
        }
        seg g = s->clip[i];
        const uint32_t at = s->pos + g.start;
        if (at >= TAPE_LEN) {
            continue;
        }
        seg_move(&g, at);
        if (seg_end(&g) > TAPE_LEN) {
            g.len = TAPE_LEN - g.start;
        }
        for (unsigned t = t0; t <= t1; t++) {
            if (!takes[t]) {
                takes[t] = s->next_take++;
            }
            g.take = takes[t];
            if (place(s, t, g, 0)) {
                s->warn = WARN_TAKES;
            }
        }
    }
    s->pos = clamp_pos((int32_t)(s->pos + s->clip_len)); /* the tape moves to the end of what was dropped */
    s->frac = 0;
    if (rolling(s)) {
        cue(s);
    }
}

static void split_track(tape_state *s, unsigned t)
{
    const uint16_t take = take_at(s, t, s->pos);
    if (!take) {
        return;
    }
    for (unsigned i = 0; i < s->count[t]; i++) {
        seg *g = &s->segs[t][i];
        if (g->start < s->pos && seg_end(g) > s->pos) {
            if (s->count[t] >= SEGS) {
                s->warn = WARN_TAKES;
                return;
            }
            seg right = *g;
            right.start = s->pos;
            right.len = seg_end(g) - s->pos;
            g->len = s->pos - g->start;
            seg_insert(s, t, i + 1u, &right);
            break;
        }
    }
    relabel(s, t, take, s->next_take++, s->pos);
    invalidate(s, t);
}

/* Split, join: the selected track's take, or both of its linked pair's (E353). */
static void split(tape_state *s)
{
    unsigned e0, e1;
    edit_tracks(s, &e0, &e1);
    for (unsigned t = e0; t <= e1; t++) {
        split_track(s, t);
    }
}

/* Issue #80: the audio path's two steps of a reclaim (the tables are this side's, so what they use is measured here).
 * Asked: one past the last pool sample a track's segment or the clipboard uses, up to a chunk's edge; if that is
 * below the pool's top and no recording is open, it is proposed and no recording opens till it is taken; else the
 * reclaim ends. Cleared (the main loop emptied the slots above it): the pool's top comes down to it. */
static JIM_COLD void pool_reclaim(tape_state *s)
{
    if (s->reclaim == RECLAIM_ASKED) {
        uint32_t need = 0;
        for (unsigned t = 0; t < TRACKS; t++) {
            for (unsigned i = 0; i < s->count[t]; i++) {
                const seg *g = &s->segs[t][i];
                const uint32_t end = seg_pool_lo(g, g->start, seg_end(g)) + seg_pool_span(g, g->start, seg_end(g));
                need = end > need ? end : need;
            }
        }
        for (unsigned i = 0; i < s->clip_count; i++) {
            const seg *g = &s->clip[i];
            const uint32_t end = seg_pool_lo(g, g->start, seg_end(g)) + seg_pool_span(g, g->start, seg_end(g));
            need = end > need ? end : need;
        }
        for (uint32_t i = 0; s->win && i < s->win->hist_n; i++) { /* issue #127: what a kept step puts back */
            const hist_rec *r = &hist_recs(s->win)[i];
            need = r->kind == HK_TABLES && r->need > need ? r->need : need;
        }
        need = (need + CHUNK - 1u) & ~(CHUNK - 1u);
        if (s->rec_open || need >= s->pool_used) {
            s->reclaim = RECLAIM_NONE;
            return;
        }
        s->lower_to = need;
        s->reclaim = RECLAIM_MEASURED;
    } else if (s->reclaim == RECLAIM_CLEARED) {
        s->pool_used = s->pool_top = s->lower_to;
        s->table_gen++;
        s->reclaim_gen = s->table_gen; /* measured: not asked again till the tables change */
        s->reclaim = RECLAIM_NONE;
        if (s->warn == WARN_FULL) {
            s->warn = WARN_NONE;
        }
    }
}

/* E303: the window changed under the audio path (the main loop's count moved): every cursor is found again, and
 * what the main loop left to do here is done. Once in a while: not inlined. */
static __attribute__((noinline)) void window_changed(tape_state *s)
{
    s->win_gen = s->gen;
    for (unsigned t = 0; t < TRACKS; t++) {
        invalidate(s, t);
    }
    s->rec_lo = NO_REC;
    if (s->halt || s->apply) {
        s->reclaim = RECLAIM_NONE; /* the tables replaced or gone: a reclaim under way is dropped */
        s->hist_fresh = 1;         /* issue #127: and the steps kept before them */
    }
    if (s->halt) {
        s->halt = 0;
        s->rec_open = 0;
        s->transport = STOPPED;
        s->coast = s->push = 0;
        s->punch = 0;
        s->loading = 1;
    }
    if (s->apply) { /* the table from the storage (the main loop checked it): the tape as it was kept */
        const table_file *f = table_buffer(s);
        s->pool_used = s->pool_top = f->pool_used;
        s->next_take = f->next_take;
        s->clip_count = f->clip_count;
        s->clip_multi = f->clip_multi;
        s->clip_len = f->clip_len;
        s->any_wide = 0;
        for (unsigned t = 0; t < TRACKS; t++) {
            s->count[t] = f->count[t];
            for (unsigned i = 0; i < SEGS; i++) {
                s->segs[t][i] = f->segs[t][i];
                s->any_wide |= i < f->count[t] ? f->segs[t][i].wide : 0u;
            }
        }
        for (unsigned i = 0; i < CLIP; i++) {
            s->clip[i] = f->clip[i];
            s->clip_track[i] = f->clip_track[i];
        }
        s->rec_open = 0;
        update_end(s);
        s->apply = 0;
        s->loading = 0;
    }
    if (__builtin_expect(s->reclaim != RECLAIM_NONE, 0)) {
        pool_reclaim(s);
    }
    /* the screen drawn a moment longer (animating), so the frame after "loading" came or went is shown: the bar
     * mark's count, with a bar no tape has */
    s->snap_flash = RATE / 4u;
    s->snap_bar = 0xFFFFFFFFu;
}

/* Shift + split: the take under the head joins the nearer of its neighbours. */
static void join_track(tape_state *s, unsigned t)
{
    const uint16_t take = take_at(s, t, s->pos);
    unsigned f, l;
    if (!take || !take_range(s, t, take, &f, &l)) {
        return;
    }
    const uint32_t before = f > 0 ? s->segs[t][f].start - seg_end(&s->segs[t][f - 1u]) : 0xFFFFFFFFu;
    const uint32_t after = l + 1u < s->count[t] ? s->segs[t][l + 1u].start - seg_end(&s->segs[t][l]) : 0xFFFFFFFFu;
    if (before == 0xFFFFFFFFu && after == 0xFFFFFFFFu) {
        return;
    }
    relabel(s, t, before <= after ? s->segs[t][f - 1u].take : s->segs[t][l + 1u].take, take, 0);
}

static void join(tape_state *s)
{
    unsigned e0, e1;
    edit_tracks(s, &e0, &e1);
    for (unsigned t = e0; t <= e1; t++) {
        join_track(s, t);
    }
}

/* Shift + blue: the take moves along the tape, stopping where it would touch another; a linked pair's two together,
 * as far as both can go (E353). */
static void slide(tape_state *s, int detents)
{
    unsigned e0, e1, f[2] = { 0, 0 }, l[2] = { 0, 0 }, have = 0;
    edit_tracks(s, &e0, &e1);
    int32_t d = detents * (int32_t)SLIDE_STEP;
    for (unsigned k = 0; k <= e1 - e0; k++) {
        const unsigned t = e0 + k;
        uint16_t *kept = k ? &s->slide_take2 : &s->slide_take;
        uint16_t take = *kept;
        if (!take || !take_range(s, t, take, &f[k], &l[k])) {
            take = take_at(s, t, s->pos);
            if (!take || !take_range(s, t, take, &f[k], &l[k])) {
                continue;
            }
            *kept = take;
        }
        have |= 1u << k;
        /* each clamp moves d towards 0, inside the room each track has (which holds 0): it stays in the last's */
        const int32_t lo = f[k] > 0 ? (int32_t)seg_end(&s->segs[t][f[k] - 1u]) : 0;
        const int32_t hi = l[k] + 1u < s->count[t] ? (int32_t)s->segs[t][l[k] + 1u].start : (int32_t)TAPE_LEN;
        const int32_t start = (int32_t)s->segs[t][f[k]].start, end = (int32_t)seg_end(&s->segs[t][l[k]]);
        d = start + d < lo ? lo - start : end + d > hi ? hi - end : d;
    }
    if (!have) {
        return;
    }
    for (unsigned k = 0; k <= e1 - e0; k++) {
        const unsigned t = e0 + k;
        if (!(have & (1u << k))) {
            continue;
        }
        for (unsigned i = f[k]; i <= l[k]; i++) {
            seg_move(&s->segs[t][i], (uint32_t)((int32_t)s->segs[t][i].start + d));
        }
        invalidate(s, t);
    }
    s->table_gen++;
    update_end(s);
}

/* The whole tape emptied (settings, "erase tape"; issue #127: shift + stop is the OS's undo now). The loop and the
 * memos stay; the room the takes held is reclaimed as any erased sound's (pool_reclaim). Not a step, and the steps
 * before it leave the history (the owner, 2026-12-20): an erase frees the room, which a step kept would hold. */
static void erase_all(tape_state *s)
{
    stop_recording(s);
    s->edit = ED_NONE;
    s->hist_fresh = 1;
    for (unsigned t = 0; t < TRACKS; t++) {
        s->count[t] = 0;
        invalidate(s, t);
    }
    s->table_gen++;
    update_end(s);
}

/* ---- issue #127: the history (hist_rec) ---- */

static void set_semis(tape_state *s, int semis);

static void tables_copy(tables *to, const tables *from)
{
    for (unsigned t = 0; t < TRACKS; t++) {
        to->count[t] = from->count[t];
        for (unsigned i = 0; i < from->count[t] && i < SEGS; i++) {
            to->segs[t][i] = from->segs[t][i];
        }
    }
}

/* The step `id` undone (`back`) or done again: its tables, or its speed, put back. From the core (JIM_EVENT_UNDO), in
 * the audio path, as every edit is: a recording open is ended first (what it took is kept on the tape as it was
 * before the step, or after it: the step's own tables, as the core asked). A step the tape no longer keeps (more
 * than it has room for, or from before a song was read): nothing. */
static void hist_apply(tape_state *s, uint16_t id, int back)
{
    const window *w = s->win;
    if (!w || !w->hist_n || s->loading || s->hist_fresh) {
        return;
    }
    const hist_rec *r = &hist_recs(w)[id % w->hist_n];
    if (r->id != id || r->kind == HK_NONE) {
        return;
    }
    if (r->kind == HK_SPEED) {
        set_semis(s, r->semis[back ? 0 : 1]);
        s->hist_semis = s->semis;
        return;
    }
    stop_recording(s);
    const tables *from = &r->was[back ? 0 : 1];
    s->any_wide = 0;
    for (unsigned t = 0; t < TRACKS; t++) {
        s->count[t] = from->count[t] <= SEGS ? from->count[t] : SEGS;
        for (unsigned i = 0; i < s->count[t]; i++) {
            s->segs[t][i] = from->segs[t][i];
            s->any_wide |= from->segs[t][i].wide;
        }
        invalidate(s, t);
    }
    tables_copy(hist_base(w), from); /* the next step's "before" */
    s->slide_take = s->slide_take2 = 0;
    s->edit = ED_NONE;
    s->table_gen++;
    s->hist_gen = s->table_gen; /* put back: no step of its own */
    update_end(s);
}

/* The step `id` left the core's history: what its tables kept may be recorded over (pool_reclaim asked again). */
static void hist_gone(tape_state *s, uint16_t id)
{
    const window *w = s->win;
    if (!w || !w->hist_n) {
        return;
    }
    hist_rec *r = &hist_recs(w)[id % w->hist_n];
    if (r->id == id && r->kind != HK_NONE) {
        r->kind = HK_NONE;
        s->hist_freed = 1; /* the main loop: the storage told, the pool's top measured again (hist_step) */
    }
}

/* E353: tracks 2p + 1 and 2p + 2 linked as a stereo pair, or no longer: what is recorded from now (an open recording
 * ends here and goes on as the new one), what the edits act on, and the tracks service's word, so a mixer pans them. */
static void link_toggle(tape_state *s, unsigned p)
{
    stop_recording(s);
    s->stereo ^= (uint8_t)(1u << p);
    s->link_pair = (uint8_t)p;
    s->link_flash = RATE + RATE / 4u; /* the pop-up a second, then a quarter's frames drawn without it (animating) */
    (void)jim_tracks_link(s->svc, s->stereo);
}

static void loop_set(tape_state *s, uint32_t start, uint32_t end, uint32_t step)
{
    if (end <= start) {
        end = start + step;
    }
    s->loop_start = start;
    s->loop_end = end > TAPE_LEN ? TAPE_LEN : end;
    s->loop_set = 1;
    s->next_set = 0;
}

/* The bar line nearest p (the owner, 2026-12-04: loop points snap to bars). */
static uint32_t nearest_bar(const tape_state *s, uint32_t p)
{
    const uint32_t bar = bar_len(s);
    return (p + bar / 2u) / bar * bar;
}

/* A loop point put on bar line p: its bar's number flashes green a second. */
static void snapped(tape_state *s, uint32_t p)
{
    s->snap_bar = p / bar_len(s);
    s->snap_flash = RATE;
}

static void trick(tape_state *s, unsigned n, int down, int shift)
{
    if (n >= 6) { /* memos 1 and 2: shift stores, holding recalls */
        const unsigned m = n - 6u;
        if (down && shift) {
            s->memos[m] = (memo){ s->speed, s->rec_level, 1, s->semis };
        } else if (down) {
            s->memo_held |= (uint8_t)(1u << m);
        } else {
            s->memo_held &= (uint8_t)~(1u << m);
        }
        return;
    }
    if (!down) {
        if ((n == 3 && s->trick == TRICK_BREAK) || (n == 4 && s->trick == TRICK_REVERSE) ||
            (n == 5 && s->trick == TRICK_CHOP)) {
            s->trick = TRICK_NONE; /* the sound goes back to the true head */
        }
        return;
    }
    switch (n) {
    case 0: { /* loop in, on the nearest bar line */
        const uint32_t bar = bar_len(s), at = nearest_bar(s, s->pos);
        loop_set(s, at, s->loop_set && s->loop_end > at ? s->loop_end : at + bar, bar);
        snapped(s, at);
        break;
    }
    case 1: { /* loop out, on the nearest bar line */
        const uint32_t bar = bar_len(s);
        uint32_t at = nearest_bar(s, s->pos);
        at = at ? at : bar;
        loop_set(s, s->loop_set && s->loop_start < at ? s->loop_start : at - bar, at, bar);
        snapped(s, at);
        break;
    }
    case 2: /* loop on and off; shift: loop the take under the head */
        if (shift) {
            unsigned f, l;
            const uint16_t take = take_at(s, s->track, s->pos);
            if (take && take_range(s, s->track, take, &f, &l)) {
                loop_set(s, s->segs[s->track][f].start, seg_end(&s->segs[s->track][l]), step_len(s));
                s->loop_on = 1;
            }
        } else {
            if (!s->loop_set) { /* no loop yet: the bar the head is in */
                const uint32_t bar = bar_len(s), at = s->pos / bar * bar;
                loop_set(s, at, at + bar, step_len(s));
            }
            s->loop_on = !s->loop_on;
        }
        break;
    case 3:
    case 4:
    case 5:
        s->trick = n == 3 ? TRICK_BREAK : n == 4 ? TRICK_REVERSE : TRICK_CHOP;
        s->vpos = s->pos;
        s->vfrac = s->frac;
        s->chop_start = s->pos;
        s->vvel = 0x7FFFFFFF; /* set from the tape's velocity at the next block */
        break;
    default:
        break;
    }
}


static void key(tape_state *s, const jim_event *e)
{
    const int down = e->velocity != 0, shift = e->note != 0;
    if (e->param == JIM_MKEY_SHIFT) { /* shift held: the four tracks shown lit, as shift + lift takes them */
        s->shift = (uint8_t)down;
        return;
    }
    if (down) {
        s->slide_take = s->slide_take2 = 0;
        s->warn = WARN_NONE;
    }
    switch (e->param) {
    case JIM_MKEY_REC:
        s->rec_down = (uint8_t)down;
        if (down && shift) { /* rec arm: the reels stop; the blue encoder moves the tape by hand, recording */
            stop_recording(s);
            s->coast = 0;
            s->transport = s->transport == ARMED ? STOPPED : ARMED;
            s->punch = 0;
        } else if (down && s->transport == PLAYING) {
            /* the owner (2026-12-04): rec held while the tape plays records at once, until rec is let go */
            s->transport = RECORDING;
            s->punch = 1;
        } else if (!down && s->punch) {
            s->punch = 0;
            if (s->transport == RECORDING) {
                stop_recording(s);
                s->transport = PLAYING; /* the tape plays on */
            }
        }
        break;
    case JIM_MKEY_PLAY:
        if (down) {
            const int was_rolling = rolling(s);
            if (!shift && s->rec_down && s->transport == RECORDING) {
                s->punch = 0; /* rec held, recording (punched in): play keeps the take going until stop */
                break;
            }
            stop_recording(s);
            s->coast = 0; /* play starts at once (the guide is silent; the owner asked only for the stop) */
            s->punch = 0;
            if (shift) { /* shift + play: the other direction */
                s->reverse = !s->reverse;
                if (s->transport == STOPPED) {
                    s->transport = PLAYING;
                }
            } else {
                /* record + play: recording on the selected track, after a bar's count with the count-in on; the
                 * tape already playing records at once (the owner, 2026-12-07: no count-in while playing) */
                s->transport = !s->rec_down ? PLAYING : s->count_in && !was_rolling ? COUNTING : RECORDING;
                s->count_pending = s->transport == COUNTING;
            }
            if (rolling(s) && !was_rolling) {
                cue(s); /* the clock's beat 1 is the tape's start: the click lines up with the bars drawn */
            }
        }
        break;
    case JIM_MKEY_STOP:
        s->stop_down = (uint8_t)down;
        if (shift) {
            break; /* shift + stop: the OS's undo (issue #127), not a stop */
        }
        if (down) {
            stop_recording(s);
            s->punch = 0;
            if ((s->transport == PLAYING || s->transport == RECORDING) && inertia_decel[s->inertia]) {
                /* the owner (2026-12-03): "inertia stop not instant stop, like the weight of a vinyl deck": the reels
                 * run down from the speed they had, the pitch falling (inertia_decel: a setting) */
                int32_t speed;
                q15 rec;
                int semis;
                effective(s, &speed, &rec, &semis);
                s->coast = s->reverse ? -speed : speed;
            } else {
                s->coast = 0; /* stop again while they run down: at once (to put a take under the head, 8.8) */
                if (s->loop_on && s->loop_set) { /* the owner (2026-12-04): stop twice goes to the loop's start */
                    s->pos = s->loop_start;
                    s->frac = 0;
                    s->push = 0;
                }
            }
            s->transport = STOPPED;
            s->next_set = 0;
        }
        break;
    case JIM_MKEY_LEFT:
    case JIM_MKEY_RIGHT: {
        const int left = e->param == JIM_MKEY_LEFT;
        if (!down) {
            if (s->wind && rolling(s)) {
                cue(s); /* wound while playing: the clock to where the head came to */
            }
            s->wind = 0;
        } else if (s->stop_down) { /* stop + left: the start; stop + right: the end of the last take */
            jump(s, left ? 0u : s->end < TAPE_LEN ? s->end : TAPE_LEN - 1u);
        } else if (shift && s->loop_on && s->loop_set && rolling(s)) {
            /* playing round a loop (the owner, 2026-12-04): the loop moves by its length, from where it is going next,
             * when this pass ends; shown faintly until then */
            const uint32_t from = s->next_set ? s->next_start : s->loop_start, len = s->loop_end - s->loop_start;
            const uint32_t start = left ? (from > len ? from - len : 0u) : from + len;
            if (start + len <= TAPE_LEN) {
                s->next_start = start;
                s->next_end = start + len;
                s->next_set = start != s->loop_start;
            }
        } else if (shift) { /* a bar back or forward, to the bar lines */
            const uint32_t bar_frames = bar_len(s), bar = s->pos / bar_frames;
            jump(s, left ? (s->pos % bar_frames ? bar * bar_frames : bar ? (bar - 1u) * bar_frames : 0u)
                         : clamp_pos((int32_t)((bar + 1u) * bar_frames)));
        } else { /* rewind and fast forward, while held */
            s->wind = (int8_t)(left ? -1 : 1);
        }
        break;
    }
    case JIM_MKEY_T1: case JIM_MKEY_T2: case JIM_MKEY_T3: case JIM_MKEY_T4: {
        const unsigned k = (unsigned)(e->param - JIM_MKEY_T1);
        if (down) {
            /* T1-T4 tracks 1-4, with shift 5-8 (the owner, 2026-12-01; again 2026-12-04, the latch gone) */
            const unsigned t = k + (shift ? 4u : 0u);
            if (s->held & (1u << (k ^ 1u))) {
                /* E353: pressed while its neighbour is held (T1 and T2, T3 and T4; with shift 5-8): the two linked as a
                 * stereo pair, or no longer; the track chosen stays the first held */
                link_toggle(s, t >> 1);
            } else if (t != s->track) {
                stop_recording(s);
                s->track = (uint8_t)t;
            }
            s->held |= (uint8_t)(1u << k);
        } else {
            s->held &= (uint8_t)~(1u << k);
        }
        break;
    }
    case JIM_MKEY_LIFT:
        if (down) {
            stop_recording(s);
            lift(s, shift);
            s->edit = ED_LIFT;
        }
        break;
    case JIM_MKEY_DROP:
        if (down) {
            drop(s);
            s->edit = ED_DROP;
        }
        break;
    case JIM_MKEY_SPLIT:
        if (down) {
            stop_recording(s);
            if (shift) {
                join(s);
            } else {
                split(s);
            }
            s->edit = shift ? ED_JOIN : ED_SPLIT;
        }
        break;
    case JIM_MKEY_S1: case JIM_MKEY_S2: case JIM_MKEY_S3: case JIM_MKEY_S4:
    case JIM_MKEY_S5: case JIM_MKEY_S6: case JIM_MKEY_S7: case JIM_MKEY_S8:
        trick(s, (unsigned)(e->param - JIM_MKEY_S1), down, shift);
        break;
    default:
        break;
    }
}


/* The tape's speed for `semis` semitones: 2^(semis / 12), Q16 (the core's pitch ratio, jim/dsp/sample.h). */
static void set_semis(tape_state *s, int semis)
{
    jim_sample_head h;
    jim_sample_step(&h, semis * 100);
    s->semis = (int8_t)semis;
    s->speed = (int32_t)(((uint32_t)h.step_whole << 16) | (h.step_fraction >> 16));
}

static JIM_COLD void stems_pressed(tape_state *s);
static JIM_COLD void erase_pressed(tape_state *s);

static void handle_event(void *state, const jim_event *e)
{
    tape_state *s = state;
    if (e->type == JIM_EVENT_SHOWN) {
        s->shown = e->value != 0;
        s->shift = 0; /* shift's lanes lit only on its page */
        s->held = 0;  /* a track key let go on another page: not held here */
    } else if (e->type == JIM_EVENT_KEY) {
        key(s, e);
    } else if (e->type == JIM_EVENT_TURN) {
        if (e->param == P_SCRUB) {
            s->push += (int32_t)e->value * PUSH_PER_DETENT;
            s->push = s->push > PUSH_MAX ? PUSH_MAX : s->push < -PUSH_MAX ? -PUSH_MAX : s->push;
        } else if (e->param == P_SLIDE) {
            slide(s, e->value);
            s->edit = ED_SLIDE;
            s->quiet = 0; /* issue #127: one step once the take rests */
        } else if (e->param == P_SPEED) { /* white: a semitone a detent (the tape keeps it, the core's rate) */
            const int to = (int)s->semis + e->value;
            set_semis(s, to < -SEMIS ? -SEMIS : to > SEMIS ? SEMIS : to);
            s->quiet = 0; /* issue #127: one step once the speed rests */
        } else if (e->param == P_STEPS) { /* shift + white: the next interval up or down (octave, fifth, fourth) */
            int to = s->semis;
            for (int n = e->value; n > 0; n--) {
                for (unsigned k = 0; k < 7u; k++) {
                    if (steps[k] > to) {
                        to = steps[k];
                        break;
                    }
                }
            }
            for (int n = e->value; n < 0; n++) {
                for (int k = 6; k >= 0; k--) {
                    if (steps[k] < to) {
                        to = steps[k];
                        break;
                    }
                }
            }
            set_semis(s, to);
            s->quiet = 0;
        } else if (e->param == P_ZOOM) {
            const int z = (int)s->zoom + e->value;
            s->zoom = (uint8_t)(z < 0 ? 0 : z >= ZOOMS ? ZOOMS - 1 : z);
            s->flash = RATE;
        } else if (e->param == P_LOOP_END || e->param == P_LOOP_START) {
            /* green: a loop point a bar a detent, on the bar lines (the owner, 2026-12-04: snap to bars) */
            const uint32_t bar = bar_len(s);
            if (!s->loop_set) {
                const uint32_t at = nearest_bar(s, s->pos);
                loop_set(s, at, at + bar, bar);
            }
            const uint32_t start = nearest_bar(s, s->loop_start), end = nearest_bar(s, s->loop_end);
            const int32_t d = (int32_t)e->value * (int32_t)bar;
            if (e->param == P_LOOP_END) {
                const int32_t to = (int32_t)end + d;
                s->loop_start = start;
                s->loop_end = to <= (int32_t)(start + bar) ? start + bar : to >= (int32_t)TAPE_LEN ? end : (uint32_t)to;
                snapped(s, s->loop_end);
            } else {
                const int32_t to = (int32_t)start + d;
                s->loop_end = end;
                s->loop_start = to < 0 ? 0u : to >= (int32_t)(end - bar) ? end - bar : (uint32_t)to;
                snapped(s, s->loop_start);
            }
            s->next_set = 0;
        }
    } else if (e->type == JIM_EVENT_TAP && e->param == 1) {
        s->count_in = !s->count_in; /* a green click: the count-in on or off */
        if (!s->count_in && s->transport == COUNTING) {
            s->transport = RECORDING; /* off while counting: recording now */
        }
    } else if (e->type == JIM_EVENT_TAP && e->param == 3) {
        s->bounce = !s->bounce; /* an orange click: out to in, the tape's own sound recorded too (a bounce) */
    } else if (e->type == JIM_EVENT_SETTING) { /* the settings page */
        const unsigned v = e->value < 0 ? 0u : (unsigned)e->value;
        if (e->param == 0) {
            s->inertia = (uint8_t)(v < INERTIAS ? v : INERTIAS - 1);
        } else if (e->param == 1) {
            s->loop_dub = v ? 1u : 0u;
        }
    } else if (e->type == JIM_EVENT_SETTING_PRESS && e->param == 2) {
        stems_pressed(s); /* white pressed on "bounce stems" (the owner: an action, not a turn) */
    } else if (e->type == JIM_EVENT_SETTING_PRESS && e->param == 3) {
        erase_pressed(s);
    } else if (e->type == JIM_EVENT_UNDO) { /* issue #127: one of its steps undone (velocity 1) or done again */
        hist_apply(s, (uint16_t)e->value, e->velocity != 0);
    } else if (e->type == JIM_EVENT_HISTORY_GONE) {
        hist_gone(s, (uint16_t)e->value);
    } else if (e->type == JIM_EVENT_TAP && e->param == JIM_PARAM_SHIFT + 1u) {
        s->loop_dub = !s->loop_dub; /* shift + green's click: recording goes on round the loop, or stops at its end */
    } else if (e->type == JIM_EVENT_PARAM) {
        if (e->param == P_LEVEL) {
            if (e->value != s->rec_level) { /* turned: its number by the meter, a second (the owner, 2026-12-04) */
                s->level_shown = RATE;
            }
            s->rec_level = e->value;
        }
    }
}

/* ---- the sound ---- */

static int16_t sat16(int32_t v)
{
    return (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
}

/* The speed and record level in effect: the memos' while held (both: halfway between). */
static void effective(const tape_state *s, int32_t *speed, q15 *rec, int *semis)
{
    *speed = s->speed;
    *semis = s->semis;
    *rec = s->rec_level;
    const memo *a = &s->memos[0], *b = &s->memos[1];
    const int ha = (s->memo_held & 1u) && a->set, hb = (s->memo_held & 2u) && b->set;
    if (ha && hb) {
        *speed = (a->speed + b->speed) / 2;
        *semis = (a->semis + b->semis) / 2; /* shown; the speed itself is halfway */
        *rec = (q15)((a->rec + b->rec) / 2);
    } else if (ha || hb) {
        const memo *m = ha ? a : b;
        *speed = m->speed;
        *semis = m->semis;
        *rec = m->rec;
    }
}

/* Moves a head (pos, frac) by `velocity` (Q16). The new whole sample, clamped to the tape. */
JIM_INLINE uint32_t advance(uint32_t *pos, uint32_t *frac, int32_t velocity)
{
    const int32_t acc = (int32_t)*frac + velocity;
    int32_t to = (int32_t)*pos + (acc >> 16);
    *frac = (uint32_t)acc & 0xFFFFu;
    if (to < 0) {
        to = 0;
        *frac = 0;
    } else if ((uint32_t)to >= TAPE_LEN - 1u) {
        to = (int32_t)TAPE_LEN - 1;
        *frac = 0;
    }
    *pos = (uint32_t)to;
    return *pos;
}

/* The per-sample path: optimised for speed where the rest of the tape is compiled for size (the unit, CMakeLists). */
#if defined(__GNUC__) && !defined(__clang__)
#define HOT __attribute__((optimize("O2")))
#else
#define HOT
#endif

/* The tape's per-sample work, for both ways process() runs: the tracks summed into the live sound, or each track on
 * its own for a mixer (the tracks service lends their buffers: m5-mix.md, E285). Inlined into both, so `tracks` is a
 * constant in each: the sum keeps its code and its bits. A track is written as its 16-bit sample times the tape's gain (Q12) shifted up by 4:
 * at the gain's top that is the sample << 16, and the sum of the tracks >> 16 is exactly what process() adds. */
JIM_INLINE void run_tape(tape_state *s, const q31 *in_left, const q31 *in_right, q31 *out_left, q31 *out_right,
                         q31 *const *tracks, uint32_t count, uint32_t frames)
{
    if (!s->pool || s->pool_len < 2) {
        for (uint32_t i = 0; i < frames; i++) { /* no memory: the live sound passes; a track is silent */
            if (tracks) {
                for (uint32_t t = 0; t < count; t++) {
                    tracks[t][i] = 0;
                }
            } else {
                out_left[i] = in_left ? in_left[i] : 0;
                out_right[i] = in_right ? in_right[i] : 0;
            }
        }
        return;
    }
    int32_t speed;
    q15 rec_level;
    int semis;
    effective(s, &speed, &rec_level, &semis);
    (void)semis;
    const int rolling = s->transport == PLAYING || s->transport == RECORDING;
    int32_t velocity = (rolling ? (s->reverse ? -speed : speed) : s->coast) + s->wind * WIND + s->push;
    if (s->trick != TRICK_NONE) {
        if (s->vvel == 0x7FFFFFFF || s->trick != TRICK_BREAK) {
            s->vvel = s->trick == TRICK_REVERSE ? -velocity : velocity; /* break starts from the tape's speed */
        } else {
            s->vvel -= (s->vvel * (int32_t)frames) >> BREAK_SHIFT; /* break: the voice spins down */
            if (s->vvel > -256 && s->vvel < 256) {
                s->vvel = 0;
            }
        }
    }
    const int rec = recording(s);
    const unsigned rt = s->track;
    /* E353: the stereo pairs. Recording onto a linked pair: its left (r0) and right (r1; TRACKS: no second). Without
     * a mixer the tape pans the pairs itself, as a mixer does (each pair's left only left, its right only right); with
     * a bounce onto a pair each side hears its own. */
    const unsigned wide = (s->stereo >> (rt >> 1)) & 1u;
    const unsigned r0 = wide ? rt & ~1u : rt, r1 = wide ? r0 + 1u : TRACKS;
    const unsigned pairs = s->stereo;
    const int sides = pairs && (!tracks || s->bounce);
    /* no pair, no wide take and no bounce: each track read and summed the plain way, as before pairs (E353) */
    const int plain = !pairs && !s->any_wide && !s->bounce;
    const uint32_t chop = s->trick == TRICK_CHOP ? step_len(s) : 1u; /* chop: a 16th of the tempo */
    /* A tape head's signal follows the tape's speed: full from a quarter of normal speed, fading to nothing as the
     * tape stops (so a stopped tape is silent, not a held sample, and stopping doesn't click). Moved towards its
     * target by at most an eighth of full scale a call. */
    {
        const int32_t v = s->trick != TRICK_NONE && s->vvel != 0x7FFFFFFF ? s->vvel : velocity;
        const int32_t speed_abs = v < 0 ? -v : v;
        const int32_t target = speed_abs >= UNITY / 4 ? Q15_MAX : speed_abs * 2;
        const int32_t step = Q15_MAX / 8;
        s->motion = target > s->motion + step ? s->motion + step : target < s->motion - step ? s->motion - step : target;
    }
    const int32_t gain = (int32_t)(4096 * (s->motion + 1) >> 15); /* Q12: unity at full motion */
    const int32_t level = ((int32_t)rec_level + 1) >> 1; /* Q14: what recording multiplies by */
    int32_t meter = s->meter - (int32_t)(((uint32_t)s->meter * frames) >> 12); /* falls about 10 times a second */
    meter = meter < 0 ? 0 : meter;
    /* E181: the tape still and its sound faded out (nothing moves it, gain 0): what the loop below would give, without
     * reading eight tracks a frame to multiply them by nothing (stopped cost as much as playing, 11 % on the unit).
     * The head doesn't move, so with a bounce the other tracks at it are one sum for the block. Bit for bit the same. */
    const int still = !rolling && s->coast == 0 && s->wind == 0 && s->push == 0 && s->trick == TRICK_NONE && gain == 0;
    if (still) {
        int32_t others = 0;
        if (s->bounce) {
            for (unsigned t = 0; t < TRACKS; t++) {
                const int32_t a = sample(s, t, s->pos), b = sample(s, t, s->pos + 1u);
                others += t == r0 || t == r1 ? 0 : a + (((b - a) * (int32_t)(s->frac >> 1)) >> 15);
            }
        }
        /* E305: nothing of the state is read inside the loop (the stores to the tracks could alias it, so the
         * compiler would read it again every frame), and the lent tracks are cleared a track at a time */
        const int shown = s->shown, bounce = s->bounce;
        for (uint32_t t = 0; tracks && t < count; t++) {
            q31 *const track = tracks[t];
            for (uint32_t i = 0; i < frames; i++) {
                track[i] = 0;
            }
        }
        for (uint32_t i = 0; i < frames; i++) {
            const q31 l = in_left ? in_left[i] : 0, r = in_right ? in_right[i] : 0;
            if ((i & 3u) == 0) {
                const int32_t mono = ((l >> 1) + (r >> 1)) >> 16;
                const int32_t x = (int32_t)sat16(bounce ? mono + others : mono) * level >> 14, ax = x < 0 ? -x : x;
                meter = ax > meter ? ax : meter;
            }
            const int32_t ll = shown ? (l >> 16) * level >> 14 : l >> 16;
            const int32_t lr = shown ? (r >> 16) * level >> 14 : r >> 16;
            if (tracks) {
                if (out_left) {
                    out_left[i] = shown ? (q31)sat16(ll) << 16 : l;
                    out_right[i] = shown ? (q31)sat16(lr) << 16 : r;
                }
            } else {
                out_left[i] = (q31)sat16(ll) << 16;
                out_right[i] = (q31)sat16(lr) << 16;
            }
        }
    }
    for (uint32_t i = 0; !still && i < frames; i++) {
        const q31 l = in_left ? in_left[i] : 0, r = in_right ? in_right[i] : 0;
        /* what is heard of the tape: every track, interpolated, at the voice if a trick has it, else the head */
        const int voiced = s->trick != TRICK_NONE;
        const uint32_t hp = voiced ? s->vpos : s->pos, hf = voiced ? s->vfrac : s->frac;
        int32_t sum = 0, own = 0, own2 = 0, only_l = 0, only_r = 0;
        for (unsigned t = 0; plain && t < TRACKS; t++) { /* (own: only with a bounce) */
            const int32_t a = sample_plain(s, t, hp), b = sample_plain(s, t, hp + 1u);
            const int32_t v = a + (((b - a) * (int32_t)(hf >> 1)) >> 15);
            sum += v;
            if (tracks && t < count) {
                tracks[t][i] = (q31)((uint32_t)(v * gain) << 4);
            }
        }
        if (!plain) { /* each track kept, so the recorded ones and the pairs' sides are found after */
            int32_t vals[TRACKS + 1u];
            for (unsigned t = 0; t < TRACKS; t++) {
                const int32_t a = sample(s, t, hp), b = sample(s, t, hp + 1u);
                const int32_t v = a + (((b - a) * (int32_t)(hf >> 1)) >> 15);
                sum += v;
                vals[t] = v;
                if (tracks && t < count) {
                    tracks[t][i] = (q31)((uint32_t)(v * gain) << 4); /* |v * gain| <= 2^27: fits Q31 shifted by 4 */
                }
            }
            vals[TRACKS] = 0; /* r1 when no pair is recorded */
            own = vals[r0];
            own2 = vals[r1];
            for (unsigned p = 0; sides && p < TRACKS / 2u; p++) {
                if ((pairs >> p) & 1u) {
                    only_l += vals[2u * p];
                    only_r += vals[2u * p + 1u];
                }
            }
        }
        if ((i & 3u) == 0) { /* the meter, every 4th frame (as the mixer's): what would be recorded, the live sound and
                              * with a bounce the other tracks (the owner, 2026-12-04) */
            const int32_t mono = ((l >> 1) + (r >> 1)) >> 16;
            const int32_t x = (int32_t)sat16(s->bounce ? mono + sum - own - own2 : mono) * level >> 14, ax = x < 0 ? -x : x;
            meter = ax > meter ? ax : meter;
        }
        /* the live sound let through: on its page at the record level (the preview), else in full */
        const int32_t ll = s->shown ? (l >> 16) * level >> 14 : l >> 16, lr = s->shown ? (r >> 16) * level >> 14 : r >> 16;
        if (tracks) {
            for (uint32_t t = TRACKS; t < count; t++) { /* tracks it hasn't got are silent */
                tracks[t][i] = 0;
            }
            if (out_left) { /* a mixer adds the tracks to what this lets through */
                out_left[i] = s->shown ? (q31)sat16(ll) << 16 : l;
                out_right[i] = s->shown ? (q31)sat16(lr) << 16 : r;
            }
        } else {
            const int32_t tape = ((sum - only_r) * gain) >> 12; /* x the motion; at its top, unity */
            const int32_t tape_r = pairs ? ((sum - only_l) * gain) >> 12 : tape; /* E353: the pairs' rights, right */
            out_left[i] = (q31)sat16(ll + tape) << 16;
            out_right[i] = (q31)sat16(lr + tape_r) << 16;
        }
        /* the voice moves on */
        if (voiced) {
            advance(&s->vpos, &s->vfrac, s->vvel);
            if (s->trick == TRICK_CHOP) { /* a 16th, over and over */
                if (s->vpos >= s->chop_start + chop) {
                    s->vpos -= chop;
                } else if (s->vpos < s->chop_start) {
                    s->vpos += chop;
                }
            }
        }
        /* the true head moves */
        const uint32_t from = s->pos;
        const uint32_t to = advance(&s->pos, &s->frac, velocity);
        /* the loop: back to its start from its end (and from its start to its end, backwards) */
        int wrap = 0;
        int32_t rec_to = (int32_t)to;
        if (s->loop_on && s->loop_end > s->loop_start) {
            if (velocity > 0 && from < s->loop_end && to >= s->loop_end) {
                wrap = -(int)1;
                rec_to = (int32_t)s->loop_end; /* recording fills the pass up to the loop's end, no further */
            } else if (velocity < 0 && from >= s->loop_start && to < s->loop_start) {
                wrap = 1;
                rec_to = (int32_t)s->loop_start - 1;
            }
        }
        if (rec && velocity != 0 && recording(s)) {
            /* the input, plus with a bounce what the tape plays but this track, at every sample crossed; onto a linked
             * pair (E353) the input's left into its left and right into its right, each with the bounce's own side */
            int32_t x = wide ? l >> 16 : ((l >> 1) + (r >> 1)) >> 16, xr = 0;
            if (s->bounce) {
                x += wide ? sum - only_r - own : sum - own;
            }
            x = (int32_t)sat16(x) * level >> 14; /* the level at its top is unity */
            if (wide) {
                xr = (int32_t)sat16(s->bounce ? (r >> 16) + sum - only_l - own2 : r >> 16) * level >> 14;
            }
            rec_moved(s, (int32_t)from, rec_to, velocity < 0, x, xr, wide);
        }
        if (wrap) {
            const uint32_t len = s->loop_end - s->loop_start;
            const int ends = !s->loop_dub && !s->punch && s->transport == RECORDING;
            rec_close(s, ends); /* each pass is a segment over the last: overdub; faded out only if the take ends */
            if (ends) {
                /* the owner (2026-12-04): the loop's end ends the take; the tape goes round and plays it (shift + green's
                 * click: overdub on every pass, the OP-1's way). Rec held (a punch) records on round it */
                s->transport = PLAYING;
            }
            s->pos = wrap < 0 ? to - len : to + len;
            if (s->next_set) { /* the loop moved while this pass played: on round the new one */
                const uint32_t into = s->pos - s->loop_start;
                s->loop_start = s->next_start;
                s->loop_end = s->next_end;
                s->pos = s->loop_start + into;
                s->next_set = 0;
            }
            s->cue_due = 1; /* round the loop: the clock back to its start */
        }
        if (s->pos >= TAPE_LEN - 1u && velocity > 0 && rolling) {
            stop_recording(s);
            s->transport = STOPPED; /* the tape's end */
        }
    }
    /* E307: below 128 (-48 dB, the meter's floor: jim_ui_meter_db draws nothing there) it is 0. Its fall (frames/4096
     * of it a block) stops short of 0 at small values, and a meter that isn't 0 keeps the page animating: a stopped
     * tape drew its whole page every frame for nothing. */
    s->meter = meter < 128 ? 0 : meter;
    if (!rec) {
        rec_commit(s);
    }
    if (s->push != 0) { /* the flywheel slows: drag and friction, for the frames this call moved */
        const int32_t a = s->push < 0 ? -s->push : s->push;
        const int32_t slow = (int32_t)(((uint32_t)a * frames) >> DRAG_SHIFT) + FRICTION * (int32_t)frames;
        s->push = a <= slow ? 0 : s->push < 0 ? s->push + slow : s->push - slow;
        s->cue_due |= s->push == 0 && rolling; /* scrubbed while playing: the clock to where the head came to */
    }
    if (s->coast != 0) { /* the reels running down after stop: a constant deceleration */
        const int32_t decel = inertia_decel[s->inertia < INERTIAS ? s->inertia : INERTIA_START];
        const int32_t a = s->coast < 0 ? -s->coast : s->coast, slow = (decel ? decel : 65536) * (int32_t)frames;
        s->coast = a <= slow ? 0 : s->coast < 0 ? s->coast + slow : s->coast - slow;
    }
}

/* The count-in's beats from the clock at this block's first frame: the next beat, in Q8 frames (0: one starts now). */
static void count_begin(tape_state *s)
{
    const jim_clock *c = s->clock;
    s->count_pending = 0;
    if (c && c->frames_per_tick_q16) {
        const uint32_t tick8 = c->frames_per_tick_q16 >> 8; /* Q8 frames a tick: x 96 stays under 2^25 at 40 BPM */
        const uint32_t into = c->tick - (jim_tick_mul_hi(c->tick, 0xAAAAAAABu) >> 6) * JIM_PPQN; /* tick % 96 */
        const uint32_t phase8 = jim_tick_phase(c->tick_fraction, c->frames_per_tick_q16) >> 8;
        s->beat_q8 = (int32_t)(tick8 * JIM_PPQN);
        s->count_q8 = into == 0 && phase8 == 0 ? 0 : (int32_t)((JIM_PPQN - into) * tick8 - phase8);
        s->count_beats = c->beats_per_bar >= 1u && c->beats_per_bar <= 16u ? c->beats_per_bar : 4u;
    } else {
        s->beat_q8 = (int32_t)(BAR / 4u) << 8;
        s->count_q8 = 0;
        s->count_beats = 4;
    }
    s->count_left = s->count_beats;
}

/* A beat of the count-in, now: a click, or after the bar's last, recording. */
static void count_beat(tape_state *s)
{
    if (!s->count_left) {
        s->transport = RECORDING;
        s->cue_due = 1; /* the bar counted: the clock to the head, which starts now */
        return;
    }
    if (!(s->clock && s->clock->running)) { /* the metronome isn't clicking: the tape does */
        const int first = s->count_left == s->count_beats;
        s->click_phase = 0x40000000u; /* a cosine: full at once */
        s->click_step = first ? s->click_accent_inc : s->click_inc;
        s->click_env = first ? 2 * CLICK_LEVEL : CLICK_LEVEL;
        s->click_left = CLICK_FRAMES;
    }
    s->count_left--;
    s->count_q8 += s->beat_q8;
}

/* Rec held and a keyboard key (the owner, 2026-12-04; ADR 0012: RECORD asked by the host): record from now, no
 * count-in (it would lose the note), and carry on until stop; already recording: nothing. */
static void record_now(tape_state *s)
{
    if (s->transport != RECORDING && s->transport != COUNTING) {
        const int was_rolling = rolling(s);
        stop_recording(s);
        s->coast = 0;
        s->transport = RECORDING;
        s->count_pending = 0;
        if (!was_rolling) {
            cue(s);
        }
    }
}

/* The state, before the block (ADR 0012): what others asked since the last. The tape's own keys came to it already,
 * so a change it made itself finds it there and does nothing. */
static void follow(tape_state *s)
{
    const jim_transport_status *t = s->shared;
    if (s->rate_posted && t->rate_q16 != s->rate_posted) {
        /* the rate set by someone else: a tempo set puts it back to 1 (the OP-1's rule), the tape's speed with it */
        if (t->rate_q16 == 65536u) {
            set_semis(s, 0);
        } else {
            s->speed = (int32_t)t->rate_q16;
        }
        s->rate_posted = t->rate_q16;
    }
    const uint8_t running_now = t->clock.running, recording_now = t->recording;
    if (recording_now && !s->seen_recording && !s->posted_recording) { /* not the tape's own `record` coming back */
        record_now(s);
    }
    if (running_now && !s->seen_running && s->transport == STOPPED) {
        s->transport = PLAYING; /* started by someone else */
        s->coast = 0;
        cue(s);
    } else if (!running_now && s->seen_running && (rolling(s) || s->transport == COUNTING)) {
        stop_recording(s); /* stopped by someone else: at once */
        s->coast = 0;
        s->punch = 0;
        s->transport = STOPPED;
        s->next_set = 0;
    }
    s->seen_running = running_now;
    s->seen_recording = recording_now;
}

/* After the block: the tape's speed as the rate, its transport as start, stop and record, when they changed. */
static void tell(tape_state *s)
{
    int32_t speed;
    q15 rec;
    int semis;
    effective(s, &speed, &rec, &semis);
    const uint32_t rate = speed > 0 ? (uint32_t)speed : 65536u;
    if (rate != s->rate_posted || !s->rate_posted) {
        if (jim_transport_rate(s->ts, rate) == 0) {
            s->rate_posted = rate;
        }
    }
    const uint8_t running_now = rolling(s) || s->transport == COUNTING;
    const uint8_t recording_now = s->transport == RECORDING || s->transport == ARMED;
    if (running_now != s->posted_running) {
        (void)(running_now ? jim_transport_start(s->ts) : jim_transport_stop(s->ts));
        s->posted_running = running_now;
    }
    if (recording_now != s->posted_recording) {
        (void)jim_transport_record(s->ts, recording_now);
        s->posted_recording = recording_now;
    }
}

/* The tape for a block, split where the count-in's beats fall so recording starts on its exact frame; the click added
 * to what it lets through. Outside a count-in (and its click) one call of run_tape. */
JIM_INLINE void run_parts(tape_state *s, const q31 *in_left, const q31 *in_right, q31 *out_left, q31 *out_right,
                          q31 *const *tracks, uint32_t count, uint32_t frames)
{
    if (s->transport == COUNTING && s->count_pending) {
        const jim_clock *c = s->clock;
        if (s->count_pending == 1u && s->ts && c && c->frames_per_tick_q16) {
            /* the clock runs on unheard while stopped, its bars anywhere: the count's bar starts at its beat 1 (the
             * owner, 2026-12-07: the count clicked its 1 on the fourth). The tape was stopped (a count-in starts only
             * from there), so nothing else plays to the clock: beat 1 there at the next chunk, the count begins then,
             * the metronome's accent its first click. */
            (void)jim_transport_locate(s->ts, 0);
            s->count_pending = 2;
            s->count_q8 = INT32_MAX;
        } else {
            count_begin(s);
        }
    }
    q31 *part[2u * JIM_TAPE_TRACKS];
    count = count < 2u * JIM_TAPE_TRACKS ? count : 2u * JIM_TAPE_TRACKS;
    for (uint32_t done = 0; done < frames;) {
        uint32_t n = frames - done;
        if (s->transport == COUNTING) {
            if (s->count_q8 <= 0) {
                count_beat(s);
                continue;
            }
            const uint32_t to = ((uint32_t)s->count_q8 + 255u) >> 8; /* the first frame at or past the beat */
            n = to < n ? to : n;
        }
        for (uint32_t t = 0; tracks && t < count; t++) {
            part[t] = tracks[t] + done;
        }
        const int counting = s->transport == COUNTING;
        run_tape(s, in_left ? in_left + done : 0, in_right ? in_right + done : 0, out_left ? out_left + done : 0,
                 out_right ? out_right + done : 0, tracks ? part : 0, count, n);
        if (counting) {
            s->count_q8 -= (int32_t)(n << 8);
        }
        for (uint32_t i = 0; i < n && s->click_left && out_left; i++) { /* the click, into what is heard */
            const q31 v = q31_mul_q31(jim_sine_at(s->click_phase), s->click_env);
            s->click_phase += s->click_step;
            s->click_env = q31_mul_q31(s->click_env, CLICK_DECAY);
            s->click_left--;
            out_left[done + i] = q31_add_sat(out_left[done + i], v);
            out_right[done + i] = q31_add_sat(out_right[done + i], v);
        }
        if (!out_left) {
            s->click_left = 0; /* nowhere to put it */
        }
        done += n;
    }
}

JIM_INLINE void run(tape_state *s, const q31 *in_left, const q31 *in_right, q31 *out_left, q31 *out_right,
                    q31 *const *tracks, uint32_t count, uint32_t frames)
{
    if (s->gen != s->win_gen) { /* E303: a load and a compare a block */
        window_changed(s);
    }
    if (s->shared) {
        follow(s);
    }
    if (s->transport != COUNTING && !s->click_left) {
        run_tape(s, in_left, in_right, out_left, out_right, tracks, count, frames);
    } else {
        run_parts(s, in_left, in_right, out_left, out_right, tracks, count, frames);
    }
    if (s->cue_due) { /* the head jumped in this block (a loop, the count-in's end): where it is at the next */
        s->cue_due = 0;
        cue(s);
    }
    if (s->shared) {
        tell(s);
    }
    s->flash = s->flash > frames ? s->flash - frames : 0u;
    s->snap_flash = s->snap_flash > frames ? s->snap_flash - frames : 0u;
    s->level_shown = s->level_shown > frames ? s->level_shown - frames : 0u;
    s->link_flash = s->link_flash > frames ? s->link_flash - frames : 0u;
    s->quiet = s->quiet < HIST_SETTLE ? s->quiet + frames : s->quiet; /* issue #127 */
    if (s->erase_left) { /* "erase tape" asked and not pressed again in time, or "erased" shown long enough: ready */
        s->erase_left = s->erase_left > frames ? s->erase_left - frames : 0u;
        s->erase_ask = s->erase_left ? s->erase_ask : (uint8_t)ERASE_READY;
    }
}

/* The tracks service (E285): while a mixer mixes the tracks (`lent`), each track on its own into the buffers lent for
 * this call, and out the live sound it lets through (the mixer adds it; the tape still records it). Otherwise the
 * tracks summed into the live sound. */
static HOT void process(void *state, const q31 *in_left, const q31 *in_right, q31 *out_left, q31 *out_right,
                        uint32_t frames)
{
    const jim_tracks_status *lent = ((const tape_state *)state)->tracks;
    if (lent && lent->lent) {
        run(state, in_left, in_right, out_left, out_right, lent->track, lent->lent, frames);
        /* issue #124: chosen for "usb out", each pair of tracks to a pair of the computer's channels, as they play
         * (before the mixer's faders); only with a mixer, which is when each track is its own */
        const jim_usb_out_status *usb = ((const tape_state *)state)->usb_out;
        for (uint32_t p = 0; usb && usb->lent && p < usb->pairs && 2u * p + 1u < lent->lent; p++) {
            (void)jim_usb_out_add(usb, p, lent->track[2u * p], lent->track[2u * p + 1u], frames);
        }
    } else {
        run(state, in_left, in_right, out_left, out_right, 0, 0, frames);
    }
}

/* ---- the screen ---- */

/* The screen is off the audio path: in SDRAM on the unit, compiled for size (JIM_COLD, E95). */
#define COLD JIM_COLD

/* All eight lanes (the owner, 2026-12-04, after seeing four and eight), each a take's waveform from the pool's peaks in
 * the lane's own colour; their numbers white, the selected one's orange; above them a ruler, each beat numbered in its bar; the tracks' numbers left of
 * them. The tape's two ends are bright lines, with nothing beyond them; where the last take ends, a dashed one. */
#define LANE_H 10
#define LANE_GAP 2
#define RULER_H (JIM_GLYPH_H + 3) /* the beats' numbers and ticks above the lanes */
#define LANE_X 11                /* left of the lanes: the tracks' numbers */
#define LOOP_COLOUR JIM_RGB(40, 220, 90) /* green: the loop's encoder */
#define LOOP_OFF_COLOUR JIM_RGB(24, 110, 48) /* the same green, dimmed: the loop's place while it is off */
/* Each lane's colour: the UI kit's track colours (the owner, 2026-12-04); red is recording's. The take under the head
 * is outlined white. */
#define LOOP_BG JIM_RGB(0, 44, 14)     /* the loop's span behind the lanes, on */
#define LOOP_OFF_BG JIM_RGB(0, 22, 8)  /* and off */
#define ICON_OFF JIM_RGB(64, 64, 64) /* the strip's icons, off */
#define SHIFT_LANE JIM_RGB(48, 26, 0)   /* shift held: the four lanes shift + lift takes, lit */

static COLD void time_text(char *out, int max, uint32_t samples)
{
    char n[12];
    const uint32_t seconds = samples / RATE;
    const uint32_t tenths = (samples % RATE) * 10u / RATE;
    jim_decimal(out, (int32_t)(seconds / 60u));
    jim_str_append(out, max, ":");
    if (seconds % 60u < 10u) {
        jim_str_append(out, max, "0");
    }
    jim_decimal(n, (int32_t)(seconds % 60u));
    jim_str_append(out, max, n);
    jim_str_append(out, max, ".");
    jim_decimal(n, (int32_t)tenths);
    jim_str_append(out, max, n);
}

/* Rewind or fast forward, the traditional way: two triangles pointing the way the tape winds (`dir` -1 or +1), each
 * ICON_H / 2 + 1 wide and ICON_H tall, the second overlapping the first by one; (x, y) the pair's top left. */
#define ICON_H 14 /* the strip's icons, as tall as the time beside them (the owner, 2026-12-04) */
#define ICON_W 10
#define WIND_W (2 * (ICON_H / 2 + 1) - 1)

/* E351: the loop's length in bars, to a tenth: "4", "2.5" (the bar the clock's, or JIM_TAPE_BPM's). */
static JIM_COLD void loop_bars_text(const tape_state *s, char *out, int max)
{
    const uint32_t bar = bar_len(s), len = s->loop_end > s->loop_start ? s->loop_end - s->loop_start : 0u;
    const uint32_t tenths = bar ? (len / 4u * 10u + bar / 8u) / (bar / 4u) : 0u; /* /4: no overflow at six minutes */
    char n[12];
    jim_decimal(out, (int32_t)(tenths / 10u));
    if (tenths % 10u) {
        jim_str_append(out, max, ".");
        jim_decimal(n, (int32_t)(tenths % 10u));
        jim_str_append(out, max, n);
    }
}

/* E351: the loop's icon with its length inside: a frame open at its top left, an arrow there pointing back, the
 * number in it; w wide, ICON_H tall, (x, y) its top left. */
static JIM_COLD void loop_icon(const jim_canvas *c, int x, int y, int w, const char *text, jim_rgb565 colour)
{
    const int top = y + 3, bottom = y + ICON_H - 1;
    jim_fill(c, x + 5, top, x + w, top + 1, colour);                /* the top, from past the arrow */
    jim_fill(c, x, top + 2, x + 1, bottom, colour);                 /* the left */
    jim_fill(c, x + w - 1, top, x + w, bottom, colour);             /* the right */
    jim_fill(c, x + 1, bottom, x + w - 1, bottom + 1, colour);      /* the bottom */
    jim_fill(c, x + 3, top - 2, x + 4, top + 3, colour);            /* the arrow's head, pointing left at the top */
    jim_fill(c, x + 2, top - 1, x + 3, top + 2, colour);
    jim_fill(c, x + 1, top, x + 2, top + 1, colour);
    const int tw = jim_text_width(1, text);
    jim_text(c, x + (w - tw) / 2, top + 2, 1, text, colour);
}
/* The count-in's metronome in one-pixel lines, as the loop's icon (the owner, 2026-12-10: "the same stroke line width
 * as the loop icon"): a body narrowing to its top, its base, and the pendulum from the base's middle out past its
 * top right; ICON_W wide, ICON_H tall, (x, y) its top left. */
static JIM_COLD void metronome_icon(const jim_canvas *c, int x, int y, jim_rgb565 colour)
{
    const int last = ICON_H - 2; /* the sides' last row, above the base */
    jim_fill(c, x + 3, y, x + ICON_W - 3, y + 1, colour);              /* the top */
    for (int r = 1; r <= last; r++) {
        const int out = (r - 1) * 3 / (last - 1); /* 0 .. 3: the sides widen to the base */
        jim_fill(c, x + 3 - out, y + r, x + 4 - out, y + r + 1, colour);
        jim_fill(c, x + ICON_W - 4 + out, y + r, x + ICON_W - 3 + out, y + r + 1, colour);
    }
    jim_fill(c, x, y + ICON_H - 1, x + ICON_W, y + ICON_H, colour);    /* the base */
    for (int r = 0; r <= last; r++) {                                   /* the pendulum, leaning right */
        const int px = x + ICON_W / 2 + (last - r) * 4 / last;
        jim_fill(c, px, y + r, px + 1, y + r + 1, colour);
    }
}
static COLD void wind_icon(const jim_canvas *c, int x, int y, int dir, jim_rgb565 colour)
{
    const int half = ICON_H / 2;
    for (int r = 0; r < ICON_H; r++) {
        const int w = 1 + (r < half ? r : ICON_H - 1 - r); /* 1..half+1..1: a triangle on its side */
        for (int k = 0; k < 2; k++) {
            const int base = x + k * half;
            if (dir > 0) { /* pointing right: flat on the left */
                jim_fill(c, base, y + r, base + w, y + r + 1, colour);
            } else {       /* pointing left: flat on the right */
                jim_fill(c, base + half + 1 - w, y + r, base + half + 1, y + r + 1, colour);
            }
        }
    }
}

/* Record as tall as play and the winds (the owner, 2026-12-04): a disc ICON_H across. */
static COLD void rec_icon(const jim_canvas *c, int x, int y, jim_rgb565 colour)
{
    const int r2 = ICON_H * ICON_H; /* (2 dy + 1)^2 + (2 dx + 1)^2 <= ICON_H^2, in doubled units */
    for (int row = 0; row < ICON_H; row++) {
        const int dy = 2 * row + 1 - ICON_H;
        int w = 0;
        while (w * 2 + 2 <= ICON_H && (2 * w + 1) * (2 * w + 1) + dy * dy <= r2) {
            w++;
        }
        if (w) {
            jim_fill(c, x + ICON_H / 2 - w, y + row, x + ICON_H / 2 + w, y + row + 1, colour);
        }
    }
}

static COLD int x_of(uint32_t p, uint32_t head, int mid, int32_t per_px)
{
    return mid + ((int32_t)p - (int32_t)head) / per_px;
}

/* log2(1 + i/16), Q12. */
static const int16_t log2_16[17] = { 0, 358, 696, 1016, 1319, 1607, 1882, 2145, 2396, 2637, 2869, 3092, 3307, 3514,
                                     3715, 3908, 4096 };

/* A level (Q15, above 0) in whole dB below full scale, rounded: 20 log10(v / 2^15) = 6.0206 log2(v / 2^15), the
 * logarithm from its top bit and a table of the rest (within 0.01 dB). */
static COLD int level_db(q15 v)
{
    int b = 14;
    while (b > 0 && !(v >> b)) {
        b--;
    }
    const int32_t m = ((int32_t)v << (15 - b)) - 32768; /* 0 .. 32767: the mantissa past its 1 */
    const int i = m >> 11, r = m & 2047;
    const int32_t l = log2_16[i] + (((log2_16[i + 1] - log2_16[i]) * r) >> 11);
    const int32_t x = (b - 15) * 4096 + l; /* log2(v / 2^15), Q12: -61440 .. 0 */
    return (int)((x * 24660 + (1 << 23)) >> 24); /* x 6.0206 (24660 / 4096), Q12 out, rounded */
}

/* A take's waveform darker behind it: its colour at a third. */
static COLD jim_rgb565 dark(jim_rgb565 c)
{
    const unsigned r = (c >> 11) & 31u, g = (c >> 5) & 63u, b = c & 31u;
    return (jim_rgb565)(((r / 3u) << 11) | ((g / 3u) << 5) | (b / 3u));
}

/* The loudest of the pool's samples [lo, hi] as the peaks keep it (0-255), looking at 16 peaks at most. */
static COLD unsigned pool_peak(const tape_state *s, uint32_t lo, uint32_t hi)
{
    if (!s->pool_len || lo >= s->pool_max) {
        return 0;
    }
    hi = hi < s->pool_max ? hi : s->pool_max - 1u;
    const uint32_t a = lo >> PEAK_SHIFT, b = hi >> PEAK_SHIFT, stride = (b - a) / 16u + 1u;
    unsigned most = 0;
    for (uint32_t i = a; i <= b; i += stride) { /* E303: each chunk's peaks are in its slot; one not here: a thin band */
        const uint32_t k = i >> (CHUNK_SHIFT - PEAK_SHIFT), slot = s->slot_of[k];
        const uint32_t at = i & ((CHUNK >> PEAK_SHIFT) - 1u);
        unsigned v = AWAY_PEAK;
        if (slot < SLOT_COMING) {
            v = ((const uint8_t *)&s->pool[slot * SLOT_SAMPLES + CHUNK])[at];
        } else if (s->win->song && k < PEAK_CHUNKS && peaks_kept(s)[PEAK_CHUNKS * COARSE + (k >> 3)] >> (k & 7u) & 1u) {
            v = peaks_kept(s)[k * COARSE + at / ((CHUNK >> PEAK_SHIFT) / COARSE)]; /* issue #79: away, its kept peaks */
        }
        most = v > most ? v : most;
    }
    return most;
}

/* The waveform of the tape [start, end) whose sample p is pool[base + p] (pool[base - p] reversed), in lane row y, the
 * columns [sx0, sx1): a line up and down from the lane's middle, the peak's dB on the meter's scale (-48 to 0). */
static COLD void waveform(const jim_canvas *c, const tape_state *s, uint32_t start, uint32_t end, int32_t base, int rev,
                          unsigned wide, int sx0, int sx1, int y, uint32_t head, int mid, int32_t per_px, jim_rgb565 colour)
{
    const int half = LANE_H / 2;
    for (int x = sx0; x < sx1; x++) {
        const int32_t p0 = (int32_t)head + (x - mid) * per_px, p1 = p0 + per_px - 1;
        const uint32_t a = p0 < (int32_t)start ? start : (uint32_t)p0;
        const uint32_t b = p1 >= (int32_t)end ? end - 1u : (uint32_t)p1;
        if (b < a) {
            continue;
        }
        /* (a pair's side, E353: every other pool sample, and the peaks are both sides': its pair's loudest) */
        const uint32_t pa = (uint32_t)(rev ? base - (int32_t)(b << wide) : base + (int32_t)(a << wide));
        const uint32_t pb = (uint32_t)(rev ? base - (int32_t)(a << wide) : base + (int32_t)(b << wide));
        const int h = jim_ui_meter_db((int32_t)pool_peak(s, pa, pb) << 7, half);
        jim_fill(c, x, y + half - h, x + 1, y + half + h + 1, colour);
    }
}

static COLD void dashes(const jim_canvas *c, int x, int y0, int y1, jim_rgb565 colour)
{
    for (int y = y0; y < y1; y += 3) {
        jim_fill(c, x, y, x + 1, y + 2 < y1 ? y + 2 : y1, colour);
    }
}

static COLD void draw(const void *state, const struct jim_canvas *canvas)
{
    const tape_state *s = state;
    const jim_canvas *c = canvas;
    const jim_rect a = jim_ui_safe();
    const int x0 = a.x0 + LANE_X, x1 = a.x1 - LANE_X, mid = (x0 + x1) / 2, top = a.y0 + 3;
    const int y0 = top + RULER_H + 2; /* the loop's line in the row above the lanes */
    const int32_t per_px = (int32_t)(zoom_seconds[s->zoom < ZOOMS ? s->zoom : ZOOM_START] * RATE) / (x1 - x0);
    const uint32_t head = s->trick != TRICK_NONE ? s->vpos : s->pos;
    const int32_t first = (int32_t)head - (mid - x0) * per_px, last = (int32_t)head + (x1 - mid) * per_px;
    const int lanes_end = y0 + (int)TRACKS * (LANE_H + LANE_GAP) - LANE_GAP;
    /* the tape itself: from its start to its end, nothing either side */
    const int start_x = x_of(0, head, mid, per_px), end_x = x_of(TAPE_LEN, head, mid, per_px);
    const int tx0 = start_x > x0 ? start_x : x0, tx1 = end_x < x1 ? end_x : x1;
    char line[48], n[24];

    /* shift held: the lanes it acts on lit, all eight (the owner, 2026-12-04) */
    if (s->shift && tx1 > tx0) {
        for (unsigned t = 0; t < TRACKS; t++) {
            const int y = y0 + (int)t * (LANE_H + LANE_GAP);
            jim_fill(c, tx0, y, tx1, y + LANE_H, SHIFT_LANE);
        }
    }
    /* the loop's span: a subtle green behind the lanes between its points (the owner, 2026-12-04: "a little more
     * clear"), dimmer while it is off */
    if (s->loop_set) {
        int lx0 = x_of(s->loop_start, head, mid, per_px), lx1 = x_of(s->loop_end, head, mid, per_px);
        lx0 = lx0 < x0 ? x0 : lx0;
        lx1 = lx1 > x1 ? x1 : lx1;
        if (lx1 > lx0) {
            jim_fill(c, lx0, y0, lx1, lanes_end, s->loop_on ? LOOP_BG : LOOP_OFF_BG);
        }
    }
    /* where the loop moves when this pass ends (shift + an arrow while playing): its span faintly, its edges dashed */
    if (s->next_set) {
        const int nx0 = x_of(s->next_start, head, mid, per_px), nx1 = x_of(s->next_end, head, mid, per_px);
        const int cx0 = nx0 < x0 ? x0 : nx0, cx1 = nx1 > x1 ? x1 : nx1;
        if (cx1 > cx0) {
            jim_fill(c, cx0, y0, cx1, lanes_end, LOOP_OFF_BG);
        }
        if (nx0 >= x0 && nx0 < x1) {
            dashes(c, nx0, y0, lanes_end, LOOP_COLOUR);
        }
        if (nx1 >= x0 && nx1 < x1) {
            dashes(c, nx1, y0, lanes_end, LOOP_COLOUR);
        }
    }
    jim_ui_note("tape.next_loop", s->next_set ? "set" : "none", x0, y0, 1, 1);
    /* the ruler: every beat of the clock's tempo from the tape's start, numbered in its bar (1 brighter, a taller tick
     * and a line down the lanes); zoomed out so they crowd, the bars only, numbered */
    {
        const uint32_t length = tick_len(s) ? tick_len(s) : 15052800u; /* 120 BPM without a clock */
        const uint32_t per_bar = beats_per_bar(s), beat = beat_len(s);
        const int beat_px = (int)(beat / (uint32_t)per_px);
        int every = 1; /* bars numbered: each, or each 2nd, 4th... so the numbers fit */
        while (beat_px < 10 && every < 64 && beat_px * (int)per_bar * every < 22) {
            every *= 2;
        }
        uint32_t b = first > 0 ? (uint32_t)first / beat : 0u;
        for (; b < 4096u; b++) {
            const uint32_t p = (tick_q8(b * JIM_PPQN, length) + 255u) >> 8;
            if ((int32_t)p > last || p >= TAPE_LEN) {
                break;
            }
            if ((int32_t)p < first) {
                continue;
            }
            const int x = x_of(p, head, mid, per_px);
            const uint32_t in_bar = b % per_bar, bar = b / per_bar;
            if (in_bar == 0) {
                jim_fill(c, x, top + JIM_GLYPH_H, x + 1, y0 - 2, JIM_UI_TEXT);
                jim_fill(c, x, y0, x + 1, lanes_end, JIM_UI_LINE);
            } else if (beat_px >= 4) {
                jim_fill(c, x, top + JIM_GLYPH_H + 2, x + 1, y0 - 2, JIM_UI_DIM);
                if (beat_px >= 10) {
                    dashes(c, x, y0, lanes_end, JIM_UI_LINE);
                }
            }
            if (beat_px >= 10) { /* the bar's number on its line, white; its other beats' counts grey (the owner) */
                jim_decimal(n, (int32_t)(in_bar == 0 ? bar + 1u : in_bar + 1u));
            } else if (in_bar == 0 && (bar % (uint32_t)every == 0 || (s->snap_flash && bar == s->snap_bar))) {
                jim_decimal(n, (int32_t)bar + 1);
            } else {
                continue;
            }
            const int lx = x - (jim_text_width(1, n) - 1) / 2; /* centred on its tick (the owner, 2026-12-04) */
            if (lx >= x0 - 4 && lx + jim_text_width(1, n) <= x1 + 4) {
                /* a loop point just snapped to this bar: its number green for a moment (the owner, 2026-12-04) */
                const int snap = s->snap_flash && in_bar == 0 && bar == s->snap_bar;
                jim_text(c, lx, top, 1, n, snap ? LOOP_COLOUR : in_bar == 0 ? JIM_UI_TEXT : JIM_UI_DIM);
                if (snap) {
                    jim_ui_note("tape.snap", n, lx, top, jim_text_width(1, n), JIM_GLYPH_H);
                }
            }
        }
        jim_ui_note("tape.ruler", beat_px >= 10 ? "beats" : "bars", x0, top, x1 - x0, RULER_H);
    }
    /* the loop: a green line over the lanes between its points and a marker down the lanes at each, bright when on;
     * off, the same dimmed, so where the loop sits shows before it is switched on (the owner, 2026-12-03) */
    if (s->loop_set) {
        const int lx0 = x_of(s->loop_start, head, mid, per_px), lx1 = x_of(s->loop_end, head, mid, per_px);
        const int cx0 = lx0 < x0 ? x0 : lx0, cx1 = lx1 > x1 ? x1 : lx1;
        const jim_rgb565 colour = s->loop_on ? LOOP_COLOUR : LOOP_OFF_COLOUR;
        if (cx1 > cx0) {
            jim_fill(c, cx0, y0 - 2, cx1, y0 - 1, colour);
        }
        if (lx0 >= x0 && lx0 < x1) {
            jim_fill(c, lx0, y0 - 2, lx0 + 1, lanes_end, colour);
        }
        if (lx1 >= x0 && lx1 < x1) {
            jim_fill(c, lx1, y0 - 2, lx1 + 1, lanes_end, colour);
        }
    }
    /* the lanes and their takes */
    unsigned e0, e1;
    edit_tracks(s, &e0, &e1);
    const unsigned r0 = s->rec_open ? rec_track(s) : TRACKS, r1 = s->rec_open ? r0 + s->rec_wide : TRACKS;
    for (unsigned t = 0; t < TRACKS; t++) {
        const int y = y0 + (int)t * (LANE_H + LANE_GAP);
        if (tx1 > tx0) {
            jim_fill(c, tx0, y + LANE_H / 2, tx1, y + LANE_H / 2 + 1, JIM_UI_LINE);
        }
        const uint16_t under = t >= e0 && t <= e1 ? take_at(s, t, s->pos) : 0;
        const unsigned count = s->count[t] < SEGS ? s->count[t] : SEGS;
        for (unsigned i = 0; i < count; i++) {
            const seg *g = &s->segs[t][i];
            if ((int32_t)seg_end(g) < first || (int32_t)g->start > last) {
                continue;
            }
            int sx0 = x_of(g->start, head, mid, per_px), sx1 = x_of(seg_end(g), head, mid, per_px) + 1;
            sx0 = sx0 < x0 ? x0 : sx0;
            sx1 = sx1 > x1 ? x1 : sx1;
            const jim_rgb565 colour = jim_ui_track_colour(t);
            jim_fill(c, sx0, y, sx1, y + LANE_H, dark(colour));
            waveform(c, s, g->start, seg_end(g), g->base, g->rev, g->wide, sx0, sx1, y, head, mid, per_px, colour);
            if (under && g->take == under && sx1 > sx0) { /* the take under the head: outlined */
                jim_fill(c, sx0, y, sx1, y + 1, JIM_UI_TEXT);
                jim_fill(c, sx0, y + LANE_H - 1, sx1, y + LANE_H, JIM_UI_TEXT);
            }
            if (i + 1u < count && s->segs[t][i + 1u].take == g->take) { /* a joined take: its gap bridged */
                int gx1 = x_of(s->segs[t][i + 1u].start, head, mid, per_px);
                gx1 = gx1 > x1 ? x1 : gx1;
                if (gx1 > sx1) {
                    jim_fill(c, sx1, y, gx1, y + 1, colour);
                    jim_fill(c, sx1, y + LANE_H - 1, gx1, y + LANE_H, colour);
                }
            }
        }
        if (t >= r0 && t <= r1) { /* what is being recorded (a pair's on both of its lanes) */
            const uint32_t ra = s->rec_rev ? s->rec_last : s->rec_start, rb = s->rec_rev ? s->rec_start : s->rec_last;
            int rx0 = x_of(ra, head, mid, per_px), rx1 = x_of(rb, head, mid, per_px) + 1;
            rx0 = rx0 < x0 ? x0 : rx0;
            rx1 = rx1 > x1 ? x1 : rx1;
            if (rx1 > rx0) {
                const uint32_t w = s->rec_wide, from = s->rec_start << w;
                jim_fill(c, rx0, y, rx1, y + LANE_H, dark(JIM_RED));
                const int32_t base = (s->rec_rev ? (int32_t)(s->rec_pool + from) : (int32_t)s->rec_pool - (int32_t)from) +
                                     (int32_t)(t - r0);
                waveform(c, s, ra, rb + 1u, base, s->rec_rev, w, rx0, rx1, y, head, mid, per_px, JIM_RED);
            }
        }
        /* the track's number: the selected one orange (red recording; a linked pair's both), the others white; shift
         * held, all orange (shift + lift takes them all) */
        jim_decimal(n, (int32_t)t + 1);
        jim_text(c, a.x0 + 2, y + (LANE_H - JIM_GLYPH_H) / 2, 1, n,
                 t >= e0 && t <= e1 && recording(s) ? JIM_RED
                 : (t >= e0 && t <= e1) || s->shift ? JIM_ORANGE
                                                    : JIM_UI_TEXT);
        /* E353: a linked pair, joined: a bracket between its numbers and its lanes, from the first lane's middle to
         * the second's (orange while it is the pair chosen) */
        if ((t & 1u) && linked(s, t)) {
            const int bx = x0 - 2, ya = y - LANE_GAP - LANE_H / 2, yb = y + LANE_H / 2 + 1;
            const jim_rgb565 bc = t - 1u == e0 ? JIM_ORANGE : JIM_UI_TEXT;
            jim_fill(c, bx, ya, bx + 1, yb, bc);
            jim_fill(c, bx, ya, bx + 2, ya + 1, bc);
            jim_fill(c, bx, yb - 1, bx + 2, yb, bc);
        }
    }
    {
        char pairs[24] = "";
        for (unsigned p = 0; p < TRACKS / 2u; p++) {
            if ((s->stereo >> p) & 1u) {
                if (pairs[0]) {
                    jim_str_append(pairs, sizeof pairs, " ");
                }
                jim_decimal(n, (int32_t)(2u * p + 1u));
                jim_str_append(pairs, sizeof pairs, n);
                jim_str_append(pairs, sizeof pairs, "-");
                jim_decimal(n, (int32_t)(2u * p + 2u));
                jim_str_append(pairs, sizeof pairs, n);
            }
        }
        jim_ui_note("tape.stereo", pairs[0] ? pairs : "none", a.x0, y0, LANE_X, lanes_end - y0);
    }
    /* the tape's ends, bright; where the last take ends, dashed */
    if (start_x >= x0 && start_x < x1) {
        jim_fill(c, start_x - 1, top + JIM_GLYPH_H, start_x + 1, lanes_end, JIM_UI_TEXT);
    }
    if (end_x >= x0 && end_x < x1) {
        jim_fill(c, end_x, top + JIM_GLYPH_H, end_x + 2, lanes_end, JIM_UI_TEXT);
    }
    const int last_x = x_of(s->end, head, mid, per_px);
    if (s->end && last_x >= x0 && last_x < x1) {
        dashes(c, last_x, y0, lanes_end, JIM_UI_DIM);
    }
    jim_ui_note("tape.start", start_x >= x0 ? "shown" : "off", start_x, y0, 2, lanes_end - y0);
    jim_ui_note("tape.lit", s->shift ? "8" : "1", x0, y0, x1 - x0, lanes_end - y0);
    jim_decimal(n, zoom_seconds[s->zoom < ZOOMS ? s->zoom : ZOOM_START]);
    jim_str_append(n, sizeof n, " s");
    jim_ui_note("tape.zoom", n, x0, y0, x1 - x0, lanes_end - y0);
    jim_fill(c, mid, top + JIM_GLYPH_H, mid + 1, lanes_end, recording(s) ? JIM_RED : JIM_UI_TEXT); /* the head */
    /* the record meter (the owner): the live sound after the record level, orange as its encoder, white at the top;
     * upright down the lanes' right, as their numbers are down the left (the owner, 2026-12-04), rising from the
     * bottom. The record level itself on it (2026-12-03): a mark where it puts a full-scale input; its dB in the strip. */
    int32_t speed;
    q15 rec;
    int semis;
    effective(s, &speed, &rec, &semis);
    (void)speed;
    char gain[12];
    if (rec > 0) {
        jim_decimal(gain, level_db(rec)); /* dB, the number alone (the owner) */
    } else {
        jim_str_copy(gain, sizeof gain, "off");
    }
    {
        const int mx0 = a.x1 - LANE_X + 4, mx1 = mx0 + 4, mh = lanes_end - y0;
        const int filled = jim_ui_meter_db(s->meter, mh), mark = jim_ui_meter_db(rec, mh);
        const jim_rgb565 orange = jim_ui_encoder_colour(JIM_ENCODER_4);
        {
            jim_fill(c, mx0, y0, mx1, lanes_end, JIM_UI_LINE);
            jim_fill(c, mx0, lanes_end - filled, mx1, lanes_end, s->meter >= 32000 ? JIM_UI_TEXT : orange);
            if (rec > 0) {
                jim_fill(c, mx0 - 2, lanes_end - mark - 1, mx1 + 2, lanes_end - mark + 1, orange);
            }
        }
        /* while it is turned (a second after), the level's number beside the meter at its mark, on black */
        const int gw = jim_text_width(1, gain), gx = mx0 - 4 - gw;
        int gy = lanes_end - mark - JIM_GLYPH_H / 2;
        gy = gy < y0 ? y0 : gy > lanes_end - JIM_GLYPH_H ? lanes_end - JIM_GLYPH_H : gy;
        if (s->level_shown) {
            jim_fill(c, gx - 2, gy - 2, mx0 - 2, gy + JIM_GLYPH_H + 2, JIM_BLACK);
            jim_text(c, gx, gy, 1, gain, orange);
        }
        jim_ui_note("tape.gain", gain, gx, gy, gw, JIM_GLYPH_H); /* the record level, dB, shown or not */
        jim_ui_note("tape.gain_shown", s->level_shown ? "yes" : "no", gx, gy, gw, JIM_GLYPH_H);
        jim_decimal(line, jim_ui_meter_db(s->meter, 100));
        jim_ui_note("tape.meter", line, mx0, y0, mx1 - mx0, mh); /* 0..100 of the -48..0 dB scale */
    }

    /* The strip under the lanes (the owner, 2026-12-04), one row of icons: rewind, record, play, stop, fast forward
     * (lit when on; the winds while held), then the tape's modes, each only while on: the loop (a red dot: overdub
     * round it), count-in, bounce; the tricks and memos show themselves in the sound (the owner). On the right the time, as tall as the icons,
     * and left of it, small, the bar and beat over the speed. (The record level: by the meter, while it is turned.) Anything to say (the erase's question, a
     * warning) in red in the time's place. (The reels went: fun, not functional.) */
    const int row = lanes_end + 3, text_y = row + (ICON_H - JIM_GLYPH_H) / 2; /* one row, the text centred on the icons */
    const char *transport = s->transport == RECORDING ? "rec" : s->transport == ARMED ? "arm" : s->transport == PLAYING ? "play"
                            : s->transport == COUNTING ? "count" : "stop";
    static const char *const tricks[] = { "", "break", "reverse", "chop" };
    const int ix = a.x0 + 4;
    {
        const int rolling_now = rolling(s) || s->transport == COUNTING;
        const jim_rgb565 green = jim_ui_encoder_colour(JIM_ENCODER_2), orange = jim_ui_encoder_colour(JIM_ENCODER_4);
        const struct { jim_ui_key key; int on; jim_rgb565 colour; } icons[6] = {
            { JIM_UI_KEY_NONE, recording(s) || s->transport == COUNTING, JIM_RED },  /* a disc, below */
            { JIM_UI_KEY_PLAY, s->transport == PLAYING || s->transport == RECORDING, JIM_UI_TEXT },
            { JIM_UI_KEY_NONE, !rolling_now && s->transport != ARMED, JIM_UI_TEXT }, /* a square, below */
            { JIM_UI_KEY_LOOP, s->loop_on, green },
            { JIM_UI_KEY_COUNT_IN, s->count_in, green },
            { JIM_UI_KEY_BOUNCE, s->bounce, orange },
        };
        enum { STEP = ICON_W + 4 };
        /* rewind, rec (ICON_H wide), play (ICON_W), stop (ICON_H square), fast forward; a gap; the modes, the count-in's
         * beat fitting between its icon and the loop's */
        const int rec_x = WIND_W + 4, play_x = rec_x + ICON_H + 4, stop_x = play_x + ICON_W + 2;
        const int ff = stop_x + ICON_H + 4, modes = ff + WIND_W + 9;
        enum { LOOP_W = ICON_W + 4 }; /* the loop a little wider (the owner, 2026-12-04) */
        /* E351 (the owner, 2026-12-10): the loop's length in bars inside its icon, the icon as wide as it needs */
        char loop_text[12] = "";
        if (s->loop_on) {
            loop_bars_text(s, loop_text, sizeof loop_text);
        }
        const int loop_tw = loop_text[0] ? jim_text_width(1, loop_text) : 0;
        const int loop_w = loop_tw + 8 > LOOP_W ? loop_tw + 8 : LOOP_W;
        const int icon_x[6] = { rec_x, play_x, stop_x, modes, modes + loop_w + 4 + 3, modes + loop_w + 4 + STEP + 9 };
        wind_icon(c, ix, row, -1, s->wind < 0 ? JIM_UI_TEXT : ICON_OFF);
        wind_icon(c, ix + ff, row, 1, s->wind > 0 ? JIM_UI_TEXT : ICON_OFF);
        jim_ui_note("tape.wind", s->wind < 0 ? "rewind" : s->wind > 0 ? "fast forward" : "none", ix, row, 76, 13);
        for (int i = 0; i < 6; i++) {
            const jim_rgb565 colour = icons[i].on ? icons[i].colour : ICON_OFF;
            if (i >= 3 && !icons[i].on) {
                continue; /* the modes show only while on (the owner, 2026-12-04), each in its own place */
            }
            if (i == 3 && loop_text[0]) {
                loop_icon(c, ix + icon_x[i], row, loop_w, loop_text, colour);
            } else if (i == 0) {
                rec_icon(c, ix + icon_x[i], row, colour);
            } else if (i == 4) {
                metronome_icon(c, ix + icon_x[i], row, colour);
            } else if (i == 2) {
                jim_fill(c, ix + icon_x[i], row, ix + icon_x[i] + ICON_H, row + ICON_H, colour);
            } else {
                jim_ui_mark_sized(c, ix + icon_x[i], row, icons[i].key, i == 3 ? LOOP_W : ICON_W, ICON_H, colour);
            }
        }
        if (s->loop_dub && s->loop_on) { /* recording goes on round the loop: a red dot on its icon */
            jim_fill(c, ix + icon_x[3] + loop_w - 1, row + ICON_H - 3, ix + icon_x[3] + loop_w + 2, row + ICON_H,
                     JIM_RED);
        }
        if (s->transport == COUNTING) { /* the beat counted, 1 to the bar's last, by the count-in's icon */
            char beat[4] = "";
            if (!s->count_pending && s->count_left < s->count_beats) {
                jim_decimal(beat, s->count_beats - s->count_left);
                jim_text(c, ix + icon_x[4] + ICON_W + 1, row + ICON_H - JIM_GLYPH_H, 1, beat, JIM_RED);
            }
            jim_ui_note("tape.count", beat[0] ? beat : "0", ix + icon_x[4], row, 20, 14);
        }
        if (s->reverse && s->transport != STOPPED) { /* playing backwards: a small arrow by play */
            jim_text(c, ix + icon_x[1] - 6, text_y, 1, "<", JIM_UI_TEXT);
        }
        jim_ui_note("tape.loop", s->loop_on ? "on" : s->loop_set ? "set" : "off", ix + icon_x[3], row, 10, 14);
        jim_ui_note("tape.loop_bars", loop_text[0] ? loop_text : "none", ix + icon_x[3], row, loop_w, 14);
        jim_ui_note("tape.loop_rec", s->loop_dub ? "overdub" : "stops", ix + icon_x[3], row, 10, 14);
        jim_ui_note("tape.count_in", s->count_in ? "on" : "off", ix + icon_x[4], row, 10, 14);
        jim_ui_note("tape.bounce", s->bounce ? "on" : "off", ix + icon_x[5], row, 10, 14);
        jim_ui_note("tape.trick", tricks[s->trick][0] ? tricks[s->trick] : "none", ix, row, 1, 1);
        jim_ui_note("tape.memo", s->memo_held == 3u ? "1+2" : s->memo_held == 1u ? "1" : s->memo_held ? "2" : "none",
                    ix, row, 1, 1);
    }
    jim_decimal(n, s->track + 1);
    jim_ui_note("tape.track", n, a.x0, row, 70, 14);
    jim_ui_note("tape.transport", transport, a.x0, row, 70, 14);
    jim_ui_note("tape.dir", s->reverse ? "reverse" : "forward", a.x0, row, 70, 14);

    /* the right: the bar and beat, the time; under them the record level and the speed; or something to say */
    static const char *const warnings[] = { "", "tape full", "too many takes", "storage slow" };
    const char *say = s->loading ? "loading" : storage_bad(s) ? "storage full"
                      : warnings[s->warn];
    jim_ui_note("tape.say", say[0] ? say : "none", x1 - 30, row, 30, JIM_GLYPH_H);
    {
        /* on the right, as tall as the icons (the owner, 2026-12-04): the time large; left of it, small, the bar and
         * beat over the speed (each a pixel past the row, so the two lines don't touch) */
        time_text(line, sizeof line, s->pos);
        const int tw = jim_text_width(2, line), tx = x1 - tw;
        jim_ui_note("tape.time", line, tx, row, tw, 2 * JIM_GLYPH_H);
        const char *sp = semitone_names[semis + SEMIS];
        char bar[12];
        const uint32_t beat = beat_len(s), b = s->pos / beat;
        jim_decimal(bar, (int32_t)(b / beats_per_bar(s)) + 1);
        jim_str_append(bar, sizeof bar, ".");
        jim_decimal(n, (int32_t)(b % beats_per_bar(s)) + 1);
        jim_str_append(bar, sizeof bar, n);
        const int spw = jim_text_width(1, sp), bw = jim_text_width(1, bar);
        const int top_y = row - 1, low_y = row + ICON_H - JIM_GLYPH_H + 1;
        const int bx = tx - 8 - bw, sx = tx - 8 - spw; /* right-aligned against the time */
        jim_ui_note("tape.bar", bar, bx, top_y, bw, JIM_GLYPH_H);
        jim_ui_note("tape.speed", sp, sx, low_y, spw, JIM_GLYPH_H);
        if (say[0]) { /* in their place and the time's, small */
            const int sw = jim_text_width(1, say);
            jim_text(c, x1 - sw, text_y, 1, say, JIM_RED);
        } else {
            jim_text(c, tx, row, 2, line, recording(s) ? JIM_RED : JIM_UI_TEXT);
            jim_text(c, bx, top_y, 1, bar, JIM_UI_TEXT);
            jim_text(c, sx, low_y, 1, sp, semis ? jim_ui_encoder_colour(JIM_ENCODER_3) : JIM_UI_DIM);
        }
    }

    /* for the sessions: the selected track's takes, the take under the head, the clipboard, the loop's points */
    {
        unsigned takes = 0;
        uint16_t last_take = 0;
        for (unsigned i = 0; i < s->count[s->track] && i < SEGS; i++) {
            if (s->segs[s->track][i].take != last_take) {
                takes++;
                last_take = s->segs[s->track][i].take;
            }
        }
        jim_decimal(n, (int32_t)takes);
        jim_ui_note("tape.takes", n, x0, y0, 1, 1);
        unsigned f, l;
        const uint16_t take = take_at(s, s->track, s->pos);
        if (take && take_range(s, s->track, take, &f, &l)) {
            time_text(line, sizeof line, s->segs[s->track][f].start);
            jim_str_append(line, sizeof line, "-");
            time_text(n, sizeof n, seg_end(&s->segs[s->track][l]));
            jim_str_append(line, sizeof line, n);
        } else {
            jim_str_copy(line, sizeof line, "none");
        }
        jim_ui_note("tape.take", line, x0, y0, 1, 1);
        jim_decimal(n, s->clip_count);
        jim_ui_note("tape.clip", n, x0, y0, 1, 1);
        time_text(line, sizeof line, s->loop_start);
        jim_str_append(line, sizeof line, "-");
        time_text(n, sizeof n, s->loop_end);
        jim_str_append(line, sizeof line, n);
        jim_ui_note("tape.loop_span", line, x0, y0, 1, 1);
    }
    /* E353: a pair linked or not, big for a moment */
    if (s->link_flash > RATE / 4u && !s->flash) {
        char tracks[16];
        jim_str_copy(tracks, sizeof tracks, "tracks ");
        jim_decimal(n, (int32_t)(2u * s->link_pair + 1u));
        jim_str_append(tracks, sizeof tracks, n);
        jim_str_append(tracks, sizeof tracks, "-");
        jim_decimal(n, (int32_t)(2u * s->link_pair + 2u));
        jim_str_append(tracks, sizeof tracks, n);
        const jim_ui_popup link = { tracks, (s->stereo >> s->link_pair) & 1u ? "stereo" : "mono", 0, 0, 0, 0 };
        jim_ui_big(c, &link, "tape.popup");
    }
    /* the zoom, big for a moment as it changes (the shell's pop-up: the octave's) */
    if (s->flash) {
        const jim_ui_popup zoom = { "zoom", n, 0, 0, 0, 0 };
        jim_decimal(n, zoom_seconds[s->zoom < ZOOMS ? s->zoom : ZOOM_START]);
        jim_str_append(n, sizeof n, " s");
        jim_ui_big(c, &zoom, "tape.popup");
    }
}

/* The screen moves by itself while the tape or a voice does. */
static JIM_COLD int animating(const void *state)
{
    const tape_state *s = state;
    return s->loading || s->transport == PLAYING || s->transport == RECORDING || s->transport == COUNTING || s->push != 0 || s->coast != 0 ||
           s->wind != 0 || s->flash != 0 || s->level_shown != 0 || s->snap_flash != 0 ||
           s->trick != TRICK_NONE || s->meter != 0 || s->link_flash != 0; /* the meter moving */
}

static const jim_key_help key_help[] = {
    { JIM_MKEY_REC, "hold + play or a key: rec", "arm" },
    { JIM_MKEY_PLAY, "play", "backwards" },
    { JIM_MKEY_STOP, "stop; twice: at once", 0 },
    { JIM_MKEY_LEFT, "rewind", "a bar back" },
    { JIM_MKEY_RIGHT, "fast forward", "a bar on" },
    { JIM_MKEY_S1, "loop in", 0 },
    { JIM_MKEY_S2, "loop out", 0 },
    { JIM_MKEY_S3, "loop on/off", "loop the take" },
    { JIM_MKEY_S4, "hold: brake", 0 },
    { JIM_MKEY_S5, "hold: reverse", 0 },
    { JIM_MKEY_S6, "hold: chop", 0 },
    { JIM_MKEY_LIFT, "lift take", "lift all tracks" },
    { JIM_MKEY_DROP, "drop", 0 },
    { JIM_MKEY_SPLIT, "split take", "join" },
    { JIM_MKEY_T1, "track 1", "5" },
    { JIM_MKEY_T2, "track 2", "6" },
    { JIM_MKEY_T3, "track 3", "7" },
    { JIM_MKEY_T4, "track 4", "8" },
    { 0, 0, 0 },
};

/* The tape's settings, kept across restarts (the owner, 2026-12-04; the host's live/setup): the speed, record level,
 * track, direction, count-in, the loop and what its end does to a recording, the zoom. Not what is on the tape. A
 * multitrack's load may be given the live state between process() calls (jim/module.h): it sets plain fields only. */
#define SETTINGS_VERSION 1u
#define SETTINGS_BYTES 25u

static JIM_COLD void put_u32(uint8_t *o, uint32_t v)
{
    o[0] = (uint8_t)v, o[1] = (uint8_t)(v >> 8), o[2] = (uint8_t)(v >> 16), o[3] = (uint8_t)(v >> 24);
}

static JIM_COLD uint32_t get_u32(const uint8_t *b)
{
    return (uint32_t)b[0] | (uint32_t)b[1] << 8 | (uint32_t)b[2] << 16 | (uint32_t)b[3] << 24;
}

static JIM_COLD uint32_t save(const void *state, void *out, uint32_t max)
{
    const tape_state *s = state;
    uint8_t *o = out;
    if (max < SETTINGS_BYTES) {
        return 0;
    }
    put_u32(o, (uint32_t)s->speed);
    o[4] = (uint8_t)s->semis;
    o[5] = s->track;
    o[6] = s->reverse;
    o[7] = s->count_in;
    o[8] = (uint8_t)s->rec_level, o[9] = (uint8_t)((uint16_t)s->rec_level >> 8);
    o[10] = s->inertia, o[11] = 0; /* o[11]: padding */
    o[12] = s->loop_on;
    o[13] = s->loop_set;
    o[14] = s->zoom;
    o[15] = s->loop_dub;
    put_u32(o + 16, s->loop_start);
    put_u32(o + 20, s->loop_end);
    o[24] = s->stereo;
    return SETTINGS_BYTES;
}

static JIM_COLD int load(void *state, const void *in, uint32_t bytes, uint16_t version)
{
    tape_state *s = state;
    const uint8_t *b = in;
    if (version != SETTINGS_VERSION || bytes < SETTINGS_BYTES) {
        return -1;
    }
    const int32_t speed = (int32_t)get_u32(b);
    const uint32_t start = get_u32(b + 16), end = get_u32(b + 20);
    s->speed = speed < UNITY / 4 ? UNITY / 4 : speed > UNITY * 4 ? UNITY * 4 : speed; /* -24..+24 semitones at most */
    s->semis = (int8_t)b[4] < -24 ? -24 : (int8_t)b[4] > 24 ? 24 : (int8_t)b[4];
    s->track = b[5] < TRACKS ? b[5] : 0u;
    s->reverse = b[6] ? 1u : 0u;
    s->count_in = b[7] ? 1u : 0u;
    s->rec_level = (q15)((uint16_t)(b[8] | b[9] << 8) & 0x7FFFu);
    s->zoom = b[14] < ZOOMS ? b[14] : ZOOM_START;
    s->loop_dub = b[15] & 1u;
    s->inertia = b[10] < INERTIAS ? b[10] : INERTIA_START;
    s->stereo = (uint8_t)(b[24] & ((1u << (TRACKS / 2u)) - 1u)); /* the core told at background() */
    if (start < end && end <= TAPE_LEN) {
        s->loop_start = start;
        s->loop_end = end;
        s->loop_on = b[12] ? 1u : 0u;
        s->loop_set = b[13] ? 1u : 0u;
    }
    return 0;
}

/* Its settings (the settings page): how long the reels run down; what the loop's end does to a
 * recording (shift + green's click too). */
static const char *const erase_names[] = { "ready", "sure?", "erased", 0 };
static const char *const stem_names[STEMS_FAILED + 2] = { "ready", "track 1", "track 2", "track 3", "track 4",
                                                          "track 5", "track 6", "track 7", "track 8", "done", "failed",
                                                          0 };
static const jim_setting_info tape_settings[] = {
    { "stop inertia", inertia_names },
    { "loop's end", loop_end_names },
    { "bounce stems", stem_names }, /* issue #78: white pressed starts it; pressed again while it runs stops it */
    { "erase tape", erase_names },   /* issue #127: white pressed asks, pressed again within ERASE_ASK_S erases */
    { 0, 0 },
};

/* "erase tape": a white press asks; a second within ERASE_ASK_S seconds empties every track (the owner, 2026-12-20:
 * erase moved here from shift + stop, the whole tape, with a confirmation). Refused while the table is being read:
 * what is read would put the takes back. */
static JIM_COLD void erase_pressed(tape_state *s)
{
    if (s->loading) {
        return;
    }
    if (s->erase_ask == ERASE_ASKED) {
        erase_all(s);
        s->erase_ask = ERASE_DONE;
        s->erase_left = ERASE_DONE_S * RATE;
    } else {
        s->erase_ask = ERASE_ASKED;
        s->erase_left = ERASE_ASK_S * RATE;
    }
}

static stems *stems_of(const tape_state *s)
{
    return s->win ? (stems *)(void *)((uint8_t *)s->win + s->win->stems_at) : 0;
}

static JIM_COLD uint32_t setting(const void *state, uint32_t index)
{
    const tape_state *s = state;
    const stems *st = stems_of(s);
    if (index == 3u) {
        return s->erase_ask | JIM_SETTING_ACTION; /* both actions: a white press does them */
    }
    if (index != 2u) {
        return index == 0 ? s->inertia : index == 1 ? s->loop_dub : 0u;
    }
    /* the track being bounced, and busy: the settings page shows its row loading (the UI kit's spinner) */
    return (!st ? STEMS_READY : st->shown | (st->phase != STEM_IDLE ? JIM_SETTING_BUSY : 0u)) | JIM_SETTING_ACTION;
}

/* ---- the window: the main loop (E303) ---- */

/* How many of chunk k's samples will never be written again. */
static JIM_COLD uint32_t filled(const tape_state *s, uint32_t k)
{
    const uint32_t first = k << CHUNK_SHIFT, final = s->win->final;
    return final <= first ? 0u : final - first >= CHUNK ? CHUNK : final - first;
}

/* Chunk k is wanted, `d` away: here, its slot says so; not here, it is the one to fetch if it is the nearest. */
static JIM_COLD void want_chunk(tape_state *s, uint32_t k, uint32_t d)
{
    window *w = s->win;
    if (k >= w->chunks) {
        return;
    }
    const uint32_t slot = s->slot_of[k];
    d = d > 254u ? 254u : d;
    if (slot < SLOT_COMING) {
        slot_info *in = &slot_infos(w)[slot];
        in->want = d < in->want ? (uint8_t)d : in->want;
        in->stamp = w->pass;
    } else if (slot == NO_SLOT && d < w->best_d) {
        w->best_d = d;
        w->best_k = k;
    }
}

/* The tape's stretch [a, b) is wanted on every track: each chunk under it, as far away as its nearest sample is from
 * a (`from_b`: from b), plus `cost`; the selected track's a step nearer than the others'. (The tables may change
 * under this, the audio path's: a chunk wrongly wanted for a pass, never more than the stretch holds.) */
static JIM_COLD void want_span(tape_state *s, uint32_t a, uint32_t b, uint32_t cost, int from_b)
{
    for (unsigned t = 0; t < TRACKS; t++) {
        for (unsigned i = 0; i < s->count[t] && i < SEGS; i++) {
            const seg *g = &s->segs[t][i];
            const uint32_t oa = g->start > a ? g->start : a, ob = seg_end(g) < b ? seg_end(g) : b;
            if (oa >= ob || ob - oa > AHEAD + BEHIND) {
                continue;
            }
            /* the pool's samples under [oa, ob): qa the lowest, n of them (a wide segment's every other one: into and
             * upto in the pool, halved on the tape) */
            const uint32_t qa = seg_pool_lo(g, oa, ob), n = seg_pool_span(g, oa, ob), w = g->wide;
            for (uint32_t k = qa >> CHUNK_SHIFT; k <= (qa + n - 1u) >> CHUNK_SHIFT; k++) {
                const uint32_t first = k << CHUNK_SHIFT, into = (first > qa ? first - qa : 0u) >> w;
                const uint32_t upto = (first + CHUNK - 1u - qa < n - 1u ? first + CHUNK - 1u - qa : n - 1u) >> w;
                const uint32_t lo = g->rev ? ob - 1u - upto : oa + into, hi = g->rev ? ob - 1u - into : oa + upto;
                want_chunk(s, k, cost + ((from_b ? b - 1u - hi : lo - a) >> 14) + (t != s->track));
            }
        }
    }
}

/* A slot for a chunk `d` away: a free one; else the one longest unwanted; else the one wanted from furthest, if that
 * is further than this. Never one whose sound the storage hasn't, or which the storage is reading. Its chunk leaves
 * the map (and the audio path finds its cursors again). NO_SLOT: none. */
static JIM_COLD uint32_t victim(tape_state *s, uint32_t d)
{
    window *w = s->win;
    slot_info *in = slot_infos(w);
    uint32_t idle = NO_SLOT, idle_age = 0, far = NO_SLOT, far_want = d + 4u;
    for (uint32_t i = 0; i < w->slots; i++) {
        if (in[i].state == SL_FREE) {
            return i;
        }
        if (in[i].state != SL_HERE || in[i].busy || filled(s, in[i].chunk) > in[i].kept) {
            continue;
        }
        if (in[i].want == 0xFFu) {
            if (idle == NO_SLOT || w->pass - in[i].stamp > idle_age) {
                idle = i;
                idle_age = w->pass - in[i].stamp;
            }
        } else if (in[i].want > far_want) {
            far = i;
            far_want = in[i].want;
        }
    }
    idle = idle != NO_SLOT ? idle : far;
    if (idle != NO_SLOT) {
        peaks_keep(s, idle); /* issue #79: drawn from these while it is away */
        s->slot_of[in[idle].chunk] = NO_SLOT;
        in[idle].state = SL_FREE;
        s->gen = s->gen + 1u;
    }
    return idle;
}

/* A request wasn't taken: what asking it changed, put back. */
static JIM_COLD void ask_undo(tape_state *s, const ask_note *n)
{
    window *w = s->win;
    slot_info *in = &slot_infos(w)[n->slot < w->slots ? n->slot : 0u];
    if (n->op == OP_FETCH) {
        s->slot_of[in->chunk] = NO_SLOT;
        in->state = SL_FREE;
        w->coming--;
    } else if (n->op == OP_KEEP) {
        in->busy = 0;
        in->kept = n->was;
        w->keeping--;
    } else if (n->op == OP_COMMIT) {
        w->committing = 0;
    } else {
        w->phase = W_WAIT;
    }
}

/* What an ask answered: taken (0; an isolated module's is, until the core says otherwise: `asked` moves by the next
 * pass or it wasn't), or refused. */
static JIM_COLD void ask_sent(tape_state *s, int answer, unsigned op, uint32_t slot, uint32_t was)
{
    window *w = s->win;
    w->pending_note = (ask_note){ (uint8_t)op, 0, (uint16_t)slot, was };
    if (answer != 0) {
        ask_undo(s, &w->pending_note);
    } else {
        w->pending = 1;
    }
}

/* The table the storage gave (`bytes` of it; 0: there is none) is one this tape could have written: every segment
 * on the tape and in the pool, in order. */
static JIM_COLD int seg_ok(const seg *g, uint32_t pool_used)
{
    if (!g->len || g->len > TAPE_LEN || g->start > TAPE_LEN - g->len || g->wide > 1u) {
        return 0;
    }
    const uint32_t qa = seg_pool_lo(g, g->start, seg_end(g));
    return qa <= pool_used && seg_pool_span(g, g->start, seg_end(g)) <= pool_used - qa;
}

static JIM_COLD int table_ok(const tape_state *s, const table_file *f, int32_t bytes)
{
    if (bytes != (int32_t)sizeof(table_file) || f->magic != TABLE_MAGIC || f->pool_used > s->pool_max ||
        f->clip_count > CLIP) {
        return 0;
    }
    for (unsigned t = 0; t < TRACKS; t++) {
        uint32_t end = 0;
        if (f->count[t] > SEGS) {
            return 0;
        }
        for (unsigned i = 0; i < f->count[t]; i++) {
            const seg *g = &f->segs[t][i];
            if (!seg_ok(g, f->pool_used) || g->start < end) {
                return 0;
            }
            end = seg_end(g);
        }
    }
    for (unsigned i = 0; i < f->clip_count; i++) {
        if (!seg_ok(&f->clip[i], f->pool_used) || f->clip_track[i] >= TRACKS) {
            return 0;
        }
    }
    return 1;
}

/* A request the storage carried out. */
static JIM_COLD void ask_done(tape_state *s, const ask_note *n, int32_t result)
{
    window *w = s->win;
    slot_info *in = &slot_infos(w)[n->slot < w->slots ? n->slot : 0u];
    if (n->op == OP_FETCH) { /* here now (unreadable: silence, as the storage left it) */
        in->state = SL_HERE;
        in->kept = filled(s, in->chunk);
        in->stamp = w->pass;
        s->slot_of[in->chunk] = n->slot;
        w->coming--;
        s->gen = s->gen + 1u;
    } else if (n->op == OP_KEEP) {
        in->busy = 0;
        w->keeping--;
        if (result < 0) {
            in->kept = n->was;
        }
    } else if (n->op == OP_COMMIT) {
        w->committing = 0;
        if (result >= 0) {
            w->committed_gen = w->commit_gen;
        }
    } else { /* the table: the audio path takes it at its next block */
        table_file *f = table_buffer(s);
        if (!table_ok(s, f, result)) { /* none, or not one of ours: an empty tape */
            uint8_t *raw = (uint8_t *)f;
            for (uint32_t i = 0; i < sizeof *f; i++) {
                raw[i] = 0;
            }
            f->next_take = 1;
        }
        s->apply = 1;
        w->phase = W_APPLY;
        s->gen = s->gen + 1u;
        return;
    }
    if (n->op != OP_FETCH) { /* the storage full or failing: said on the screen, tried again in a while */
        w->bad = result < 0;
        w->retry_pass = w->pass + RETRY_PASSES;
    }
}

/* The song went away (a computer has the files, and may change them): nothing in the window can be trusted. The
 * audio path stops the tape; the table is read again when the song is back. */
static JIM_COLD void window_reset(tape_state *s)
{
    window *w = s->win;
    slot_info *in = slot_infos(w);
    for (uint32_t i = 0; i < w->chunks; i++) {
        s->slot_of[i] = NO_SLOT;
    }
    for (uint32_t i = 0; i < w->slots; i++) {
        in[i].state = SL_FREE;
        in[i].busy = 0;
    }
    w->keeping = w->coming = w->committing = w->pending = w->bad = 0;
    s->reclaim = RECLAIM_NONE;
    peaks_forget(s, 0); /* issue #79: the storage's chunks read again */
    w->phase = W_WAIT;
    s->halt = 1;
    s->gen = s->gen + 1u;
}

/* What is wanted this pass, by how far it is from the head the way the tape runs: the chunks under the tracks AHEAD
 * of it (round the loop, if it is on) and BEHIND it, and the chunks the recording is about to fill. */
static JIM_COLD void wants(tape_state *s, uint32_t top)
{
    window *w = s->win;
    slot_info *in = slot_infos(w);
    for (uint32_t i = 0; i < w->slots; i++) {
        in[i].want = 0xFFu;
    }
    w->best_d = 0xFFu;
    for (uint32_t k = top >> CHUNK_SHIFT; k < (top >> CHUNK_SHIFT) + RESERVE; k++) {
        if (k < w->chunks && (k << CHUNK_SHIFT) >= top && s->slot_of[k] == NO_SLOT) {
            continue; /* nothing in it yet: given a slot below, with nothing to fetch */
        }
        want_chunk(s, k, 0);
    }
    const uint32_t h = s->pos;
    const int looping = s->loop_on && s->loop_end > s->loop_start && h >= s->loop_start && h < s->loop_end;
    const uint32_t lo = looping ? s->loop_start : 0u, hi = looping ? s->loop_end : TAPE_LEN;
    const int back = s->wind < 0 || (s->wind == 0 && (s->transport == PLAYING || s->transport == RECORDING
                                                          ? s->reverse : s->push < 0 || s->coast < 0));
    if (!back) {
        const uint32_t b = hi - h > AHEAD ? h + AHEAD : hi;
        want_span(s, h, b, 0, 0);
        if (looping && b - h < AHEAD) { /* round the loop: from its start, what is left of AHEAD */
            want_span(s, lo, h - lo > AHEAD - (b - h) ? lo + AHEAD - (b - h) : h, (b - h) >> 14, 0);
        }
        want_span(s, h > BEHIND ? h - BEHIND : 0u, h, BEHIND_COST, 1);
    } else {
        const uint32_t a = h - lo > AHEAD ? h - AHEAD : lo;
        want_span(s, a, h + 1u, 0, 1);
        if (looping && h - a < AHEAD) {
            want_span(s, hi - h > AHEAD - (h - a) ? hi - (AHEAD - (h - a)) : h, hi, (h - a) >> 14, 1);
        }
        want_span(s, h, TAPE_LEN - h > BEHIND ? h + BEHIND : TAPE_LEN, BEHIND_COST, 0);
    }
    /* issue #79: the chunks a take uses whose peaks aren't kept and that aren't here, read once for them, after all
     * the head wants (only into a free slot or one nobody wants); till none is missing, then till the tables change */
    if (w->song && w->peaks_gen != s->table_gen) {
        const uint8_t *bits = peaks_kept(s) + PEAK_CHUNKS * COARSE;
        int missing = 0;
        for (unsigned t = 0; t < TRACKS; t++) {
            for (unsigned i = 0; i < s->count[t] && i < SEGS; i++) {
                const seg *g = &s->segs[t][i];
                const uint32_t qa = seg_pool_lo(g, g->start, seg_end(g)), n = seg_pool_span(g, g->start, seg_end(g));
                for (uint32_t k = qa >> CHUNK_SHIFT; k <= (qa + n - 1u) >> CHUNK_SHIFT && k < PEAK_CHUNKS; k++) {
                    if (s->slot_of[k] == NO_SLOT && !(bits[k >> 3] >> (k & 7u) & 1u)) {
                        missing = 1;
                        want_chunk(s, k, PEAK_WANT);
                    }
                }
            }
        }
        if (!missing) {
            w->peaks_gen = s->table_gen;
        }
    }
    /* the recording's next chunks: empty slots, mapped before the audio path reaches them */
    for (uint32_t k = top >> CHUNK_SHIFT; k < (top >> CHUNK_SHIFT) + RESERVE && k < w->chunks; k++) {
        if ((k << CHUNK_SHIFT) >= top && s->slot_of[k] == NO_SLOT) {
            const uint32_t v = victim(s, 0);
            if (v == NO_SLOT) {
                break;
            }
            uint32_t *m = (uint32_t *)(void *)&s->pool[v * SLOT_SAMPLES];
            for (uint32_t i = 0; i < SLOT_BYTES / 4u; i++) {
                m[i] = 0;
            }
            in[v] = (slot_info){ (uint16_t)k, SL_HERE, 0, 0, { 0, 0, 0 }, w->pass, 0 };
            s->slot_of[k] = (uint16_t)v;
        }
    }
}

/* The nearest chunk wanted that isn't here, asked for. 1 if it was. */
static JIM_COLD int ask_fetch(tape_state *s)
{
    window *w = s->win;
    const uint32_t v = w->coming < COMING_MAX ? victim(s, w->best_d) : NO_SLOT;
    if (v == NO_SLOT) {
        return 0;
    }
    slot_infos(w)[v] = (slot_info){ (uint16_t)w->best_k, SL_COMING, 0, (uint8_t)w->best_d, { 0, 0, 0 }, w->pass, 0 };
    s->slot_of[w->best_k] = SLOT_COMING;
    w->coming++;
    w->pending_no = s->svc->song->asked;
    ask_sent(s, jim_tracks_fetch(s->svc, w->best_k, w->slots_at + v * SLOT_BYTES, SLOT_BYTES, w->best_d < NEAR), OP_FETCH,
             v, 0);
    return 1;
}

/* A chunk with sound the storage hasn't, asked to be kept: a whole one at once, the pool's last when no recording is
 * open (its end may still be faded). 1 if one was asked; `dirty` says whether any is left. */
static JIM_COLD int ask_keep(tape_state *s, int closed)
{
    window *w = s->win;
    slot_info *in = slot_infos(w);
    w->dirty = 0;
    for (uint32_t i = 0; i < w->slots; i++) {
        const uint32_t f = in[i].state == SL_HERE ? filled(s, in[i].chunk) : 0u;
        if (f <= in[i].kept) {
            continue;
        }
        w->dirty = 1;
        if (in[i].busy || (f < CHUNK && !closed) || w->keeping >= 4u) {
            continue;
        }
        const uint32_t was = in[i].kept;
        in[i].kept = f;
        in[i].busy = 1;
        w->keeping++;
        w->pending_no = s->svc->song->asked;
        ask_sent(s, jim_tracks_keep(s->svc, in[i].chunk, w->slots_at + i * SLOT_BYTES, SLOT_BYTES), OP_KEEP, i, was);
        return 1;
    }
    return 0;
}

static JIM_COLD void used_mark(uint8_t *used, const seg *g)
{
    const uint32_t qa = seg_pool_lo(g, g->start, seg_end(g)), n = seg_pool_span(g, g->start, seg_end(g));
    for (uint32_t k = qa >> CHUNK_SHIFT; k <= (qa + n - 1u) >> CHUNK_SHIFT && k < JIM_SONG_CHUNKS; k++) {
        used[k >> 3] |= (uint8_t)(1u << (k & 7u));
    }
}

/* The tables as they are now, to the storage, with which chunks they use (the rest are removed there after it): a
 * copy the audio path didn't change while it was made, or none this pass. 1 if asked. */
static JIM_COLD int ask_commit(tape_state *s)
{
    window *w = s->win;
    table_file *f = table_buffer(s);
    uint8_t *used = (uint8_t *)w + w->used_at;
    w->commit_gen = s->table_gen;
    f->magic = TABLE_MAGIC;
    f->pool_used = s->pool_used;
    f->next_take = s->next_take;
    f->clip_count = s->clip_count;
    f->clip_multi = s->clip_multi;
    f->clip_len = s->clip_len;
    for (unsigned t = 0; t < TRACKS; t++) {
        f->count[t] = s->count[t];
        for (unsigned i = 0; i < SEGS; i++) {
            f->segs[t][i] = s->segs[t][i];
        }
    }
    for (unsigned i = 0; i < CLIP; i++) {
        f->clip[i] = s->clip[i];
        f->clip_track[i] = s->clip_track[i];
    }
    if (s->table_gen != w->commit_gen || s->rec_open || !table_ok(s, f, (int32_t)sizeof *f)) {
        return 0;
    }
    for (uint32_t i = 0; i < JIM_SONG_CHUNKS / 8u; i++) {
        used[i] = 0;
    }
    for (unsigned t = 0; t < TRACKS; t++) {
        for (unsigned i = 0; i < f->count[t]; i++) {
            used_mark(used, &f->segs[t][i]);
        }
    }
    for (unsigned i = 0; i < f->clip_count; i++) {
        used_mark(used, &f->clip[i]);
    }
    for (uint32_t k = 0; k < w->hist_n; k++) { /* issue #127: the chunks a kept step puts back stay too */
        const hist_rec *r = &hist_recs(w)[k];
        for (unsigned b = 0; r->kind == HK_TABLES && b < 2u; b++) {
            for (unsigned t = 0; t < TRACKS; t++) {
                for (unsigned i = 0; i < r->was[b].count[t] && i < SEGS; i++) {
                    used_mark(used, &r->was[b].segs[t][i]);
                }
            }
        }
    }
    w->committing = 1;
    w->commit_pass = w->pass;
    w->pending_no = s->svc->song->asked;
    ask_sent(s, jim_tracks_commit(s->svc, w->table_at, (uint32_t)sizeof *f, w->used_at), OP_COMMIT, 0, 0);
    return 1;
}

/* Issue #80: the main loop's steps of a reclaim (pool_reclaim, the audio path's). Asked when the tape is stopped with
 * no recording open, the tables changed since they were last measured, and (with a song) the storage idle and the
 * tables as they are kept there: so a power cut never finds the kept tables naming a chunk recorded into again. Once
 * measured, the slots of the chunks above the proposed top are emptied (none was being fetched or kept: else it ends,
 * to be asked again), so what is recorded there starts from an empty slot the storage hasn't. */
static JIM_COLD void reclaim_step(tape_state *s)
{
    window *w = s->win;
    if (s->reclaim == RECLAIM_MEASURED) {
        if (w->song) {
            slot_info *in = slot_infos(w);
            const uint32_t k0 = s->lower_to >> CHUNK_SHIFT;
            for (uint32_t i = 0; i < w->slots; i++) {
                if (in[i].state != SL_FREE && in[i].chunk >= k0 && (in[i].state == SL_COMING || in[i].busy)) {
                    s->reclaim = RECLAIM_NONE; /* a fetch or a keep under way: not now (recording isn't held up) */
                    s->reclaim_gen = s->table_gen - 1u;  /* asked again on a later pass */
                    return;
                }
            }
            peaks_forget(s, k0); /* issue #79: recorded into again */
            for (uint32_t i = 0; i < w->slots; i++) {
                if (in[i].state == SL_HERE && in[i].chunk >= k0) {
                    s->slot_of[in[i].chunk] = NO_SLOT;
                    in[i].state = SL_FREE;
                    in[i].kept = 0;
                }
            }
        }
        s->reclaim = RECLAIM_CLEARED;
        s->gen = s->gen + 1u;
        return;
    }
    const stems *st = stems_of(s);
    if (s->reclaim != RECLAIM_NONE || s->rec_open || s->transport != STOPPED || s->table_gen == s->reclaim_gen ||
        s->pool_used == 0u || (st && st->phase != STEM_IDLE)) { /* issue #78: a bounce reads the room it would take */
        return;
    }
    if (w->song && (w->pending || w->coming || w->keeping || w->committing || w->dirty ||
                    s->table_gen != w->committed_gen)) {
        return;
    }
    s->reclaim_gen = s->table_gen;
    s->reclaim = RECLAIM_ASKED;
    s->gen = s->gen + 1u;
}

/* ---- issue #78: the stems ---- */

/* White pressed on "bounce stems": started, when nothing runs (the tape stopped, no recording open, nothing being
 * taken back: the tables copied as they are); stopped, pressed again while it runs. */
static JIM_COLD void stems_pressed(tape_state *s)
{
    stems *st = stems_of(s);
    if (!st) {
        return;
    }
    if (st->phase != STEM_IDLE) {
        st->cancel = 1; /* pressed again while it runs: stopped at the next step, the file being written dropped */
        return;
    }
    if (!s->store || s->loading || s->rec_open || s->transport != STOPPED || s->reclaim != RECLAIM_NONE) {
        st->shown = STEMS_FAILED;
        return;
    }
    for (unsigned t = 0; t < TRACKS; t++) {
        st->count[t] = s->count[t];
        for (unsigned i = 0; i < SEGS; i++) {
            st->segs[t][i] = s->segs[t][i];
        }
    }
    st->track = 0;
    st->phase = STEM_OPEN;
    st->asked = st->cancel = 0;
    st->need = NO_NEED;
    st->shown = STEMS_TRACK1;
}

static JIM_COLD void put_u16(uint8_t *o, uint32_t v)
{
    o[0] = (uint8_t)v;
    o[1] = (uint8_t)(v >> 8);
}

/* The WAV's header: mono, 16-bit, the tape's rate, `samples` long. */
static JIM_COLD void stem_header(uint8_t *h, uint32_t samples)
{
    static const char tags[4][4] = { { 'R', 'I', 'F', 'F' }, { 'W', 'A', 'V', 'E' }, { 'f', 'm', 't', ' ' },
                                     { 'd', 'a', 't', 'a' } };
    for (unsigned i = 0; i < 4u; i++) {
        h[i] = (uint8_t)tags[0][i];
        h[8u + i] = (uint8_t)tags[1][i];
        h[12u + i] = (uint8_t)tags[2][i];
        h[36u + i] = (uint8_t)tags[3][i];
    }
    put_u32(h + 4, 36u + samples * 2u);
    put_u32(h + 16, 16u);
    put_u16(h + 20, 1u); /* PCM */
    put_u16(h + 22, 1u); /* mono */
    put_u32(h + 24, RATE);
    put_u32(h + 28, RATE * 2u);
    put_u16(h + 32, 2u);
    put_u16(h + 34, 16u);
    put_u32(h + 40, samples * 2u);
}

/* "track1.wav" ... for the track being bounced. */
static JIM_COLD void stem_name(char *out, unsigned t)
{
    static const char base[] = "track1.wav";
    for (unsigned i = 0; i < sizeof base; i++) {
        out[i] = base[i];
    }
    out[5] = (char)('1' + t);
}

/* The next piece of the track, from `pos`: silence where it holds nothing, its samples where it does, till the piece
 * is full, the track ends or a chunk it needs isn't in the window (`need`: wanted, the piece ends there). */
static JIM_COLD void stem_render(tape_state *s, stems *st)
{
    const unsigned t = st->track;
    const uint32_t count = st->count[t] < SEGS ? st->count[t] : SEGS;
    uint32_t n = 0;
    st->need = NO_NEED;
    while (n < STEM_PIECE && st->pos < st->end) {
        while (st->seg < count && seg_end(&st->segs[t][st->seg]) <= st->pos) {
            st->seg++;
        }
        const seg *g = st->seg < count ? &st->segs[t][st->seg] : 0;
        uint32_t run = STEM_PIECE - n;
        if (!g || st->pos < g->start) { /* a gap: silence to the next segment */
            const uint32_t to = g ? g->start : st->end;
            run = to - st->pos < run ? to - st->pos : run;
            for (uint32_t i = 0; i < run; i++) {
                st->piece[n + i] = 0;
            }
        } else {
            const unsigned w = g->wide;
            const uint32_t q = (uint32_t)(g->rev ? g->base - (int32_t)(st->pos << w) : g->base + (int32_t)(st->pos << w));
            const int16_t *src = pool_at(s, q);
            if (!src) {
                st->need = q >> CHUNK_SHIFT;
                break;
            }
            /* the samples left in this chunk the segment's way */
            const uint32_t in = q & (CHUNK - 1u);
            const uint32_t left = g->rev ? (in >> w) + 1u : ((CHUNK - in) + (1u << w) - 1u) >> w;
            run = left < run ? left : run;
            run = seg_end(g) - st->pos < run ? seg_end(g) - st->pos : run;
            for (uint32_t i = 0; i < run; i++) {
                st->piece[n + i] = g->rev ? src[-(int32_t)(i << w)] : src[i << w];
            }
        }
        st->pos += run;
        n += run;
    }
    st->have = n;
    st->at = 0;
}

/* A request to the storage, answered `r` now: JIM_ASKED (carried out after this pass; `seen`: the count of answers
 * before it), JIM_STORAGE_NOT_NOW (asked again next pass), or a refusal (0). */
static JIM_COLD int stem_sent(stems *st, int32_t r, uint32_t seen)
{
    st->seen = seen;
    st->asked = r == JIM_ASKED;
    return r == JIM_ASKED || r == JIM_STORAGE_NOT_NOW;
}

static JIM_COLD void stem_end(stems *st, uint8_t shown)
{
    st->phase = STEM_IDLE;
    st->asked = st->cancel = 0;
    st->need = NO_NEED;
    st->shown = shown;
}

/* The file being written dropped (the old one stays), then `shown`. */
static JIM_COLD void stem_drop(tape_state *s, stems *st, uint8_t shown, uint32_t seen)
{
    st->phase = STEM_DROP;
    st->shown = shown;
    if (!stem_sent(st, jim_storage_close(s->store, 0), seen)) {
        stem_end(st, shown);
    }
}

/* The track's end, and the request that starts its stem: its file opened, or (an empty track) its old one removed. */
static JIM_COLD void stem_begin(tape_state *s, stems *st, uint32_t seen)
{
    char name[12];
    stem_name(name, st->track);
    st->end = 0;
    for (uint32_t i = 0; i < st->count[st->track] && i < SEGS; i++) {
        const uint32_t e = seg_end(&st->segs[st->track][i]);
        st->end = e > st->end ? e : st->end;
    }
    st->pos = st->seg = 0;
    st->have = st->at = 0;
    st->phase = st->end ? STEM_OPEN : STEM_REMOVE;
    const int32_t r = st->end ? jim_storage_open(s->store, name, STEM_HEAD) : jim_storage_remove(s->store, name);
    if (!stem_sent(st, r, seen)) {
        stem_end(st, STEMS_FAILED);
    }
}

/* Every main-loop pass while it runs: the chunk it waits for wanted (after wants()), then the last answer taken and
 * the next request made: one at a time. */
static JIM_COLD void stems_step(tape_state *s)
{
    stems *st = stems_of(s);
    if (!st || st->phase == STEM_IDLE) {
        return;
    }
    if (!s->store) {
        stem_end(st, STEMS_FAILED);
        return;
    }
    if (st->need != NO_NEED && s->win->song) {
        const uint32_t d = s->transport == STOPPED ? STEM_WANT_STOPPED : STEM_WANT_RUNNING;
        want_chunk(s, st->need, d);
        want_chunk(s, st->need + 1u, d + 1u);
    }
    const jim_storage_status *ss = s->store->state;
    int answered = 0;
    int32_t r = 0;
    if (st->asked) {
        if (ss->done == st->seen) {
            return; /* not carried out yet */
        }
        st->asked = 0;
        answered = 1;
        r = ss->result;
    }
    const uint32_t seen = ss->done;
    if (st->phase == STEM_DROP) {
        if (answered) {
            stem_end(st, st->shown);
        } else if (!stem_sent(st, jim_storage_close(s->store, 0), seen)) {
            stem_end(st, st->shown);
        }
        return;
    }
    if (st->cancel) { /* pressed again */
        if (st->phase == STEM_BODY || st->phase == STEM_CLOSE || (st->phase == STEM_OPEN && answered && r == 0)) {
            stem_drop(s, st, STEMS_READY, seen);
        } else {
            stem_end(st, STEMS_READY);
        }
        return;
    }
    switch (st->phase) {
    case STEM_OPEN:
        if (!answered || r == JIM_STORAGE_BUSY || r == JIM_STORAGE_NOT_READY) {
            stem_begin(s, st, seen); /* (again: another file is being written, or the storage isn't there yet) */
            return;
        }
        if (r != 0) {
            stem_end(st, STEMS_FAILED);
            return;
        }
        st->phase = STEM_BODY;
        break;
    case STEM_REMOVE:
        if (!answered) {
            stem_begin(s, st, seen);
            return;
        }
        break; /* removed, or there was none */
    case STEM_BODY:
        if (answered && r < 0) {
            stem_drop(s, st, STEMS_FAILED, seen);
            return;
        }
        st->at += answered ? (uint32_t)r : 0u;
        break;
    default: /* STEM_CLOSE */
        if (answered && r < 0) {
            stem_end(st, STEMS_FAILED);
            return;
        }
        if (!answered || r == 1) { /* not done yet */
            if (!stem_sent(st, jim_storage_close(s->store, st->head), seen)) {
                stem_end(st, STEMS_FAILED);
            }
            return;
        }
        break;
    }
    if (st->phase == STEM_BODY) {
        if (st->at >= st->have * 2u && st->pos < st->end) {
            stem_render(s, st);
        }
        if (st->at < st->have * 2u) {
            if (!stem_sent(st, jim_storage_append(s->store, (const uint8_t *)st->piece + st->at, st->have * 2u - st->at),
                           seen)) {
                stem_drop(s, st, STEMS_FAILED, seen);
            }
            return;
        }
        if (st->pos < st->end) {
            return; /* waiting for a chunk */
        }
        stem_header(st->head, st->end);
        st->phase = STEM_CLOSE;
        if (!stem_sent(st, jim_storage_close(s->store, st->head), seen)) {
            stem_end(st, STEMS_FAILED);
        }
        return;
    }
    /* this track's stem written (or its old one removed): the next */
    if (st->track + 1u >= TRACKS) {
        stem_end(st, STEMS_DONE);
        return;
    }
    st->track++;
    st->shown = (uint8_t)(STEMS_TRACK1 + st->track);
    stem_begin(s, st, seen);
}

/* ---- issue #127: the history's steps, made in the main loop ---- */

/* One past the last pool sample `t` names (0: none). */
static JIM_COLD uint32_t tables_need(const tables *t)
{
    uint32_t need = 0;
    for (unsigned k = 0; k < TRACKS; k++) {
        for (unsigned i = 0; i < t->count[k] && i < SEGS; i++) {
            const seg *g = &t->segs[k][i];
            const uint32_t end = seg_pool_lo(g, g->start, seg_end(g)) + seg_pool_span(g, g->start, seg_end(g));
            need = end > need ? end : need;
        }
    }
    return need;
}

/* 1 if the tables now are `b` (read while the audio path may change them: the caller checks table_gen after). */
static JIM_COLD int tables_now_same(const tape_state *s, const tables *b)
{
    for (unsigned t = 0; t < TRACKS; t++) {
        if (s->count[t] != b->count[t] || s->count[t] > SEGS) {
            return 0;
        }
        const uint8_t *p = (const uint8_t *)s->segs[t], *q = (const uint8_t *)b->segs[t];
        for (uint32_t i = 0; i < s->count[t] * (uint32_t)sizeof(seg); i++) {
            if (p[i] != q[i]) {
                return 0;
            }
        }
    }
    return 1;
}

/* The tables as they are now, into `to`: 1 if the audio path changed none of them meanwhile. */
static JIM_COLD int tables_take(const tape_state *s, tables *to)
{
    const uint32_t g = s->table_gen;
    for (unsigned t = 0; t < TRACKS; t++) {
        to->count[t] = s->count[t] <= SEGS ? s->count[t] : SEGS;
        for (unsigned i = 0; i < to->count[t]; i++) {
            to->segs[t][i] = s->segs[t][i];
        }
    }
    return g == s->table_gen;
}

static JIM_COLD void hist_name(const tape_state *s, char *out)
{
    static const char *const names[] = { "change", "record ", "lift", "drop", "split", "join", "slide" };
    const char *n = names[s->edit <= ED_SLIDE ? s->edit : ED_NONE];
    unsigned i = 0;
    for (; n[i]; i++) {
        out[i] = n[i];
    }
    if (s->edit == ED_REC) { /* "record 3", a pair's "record 3+4" */
        out[i++] = (char)('1' + (s->edit_track & 7u));
        if (s->edit_track & 0x80u) {
            out[i++] = '+';
            out[i++] = (char)('2' + (s->edit_track & 7u));
        }
    }
    out[i] = 0;
}

/* The next step's record: the one after the last made (the oldest kept, when all are). */
static JIM_COLD hist_rec *hist_take(tape_state *s)
{
    hist_rec *r = &hist_recs(s->win)[s->hist_next % s->win->hist_n];
    r->kind = HK_NONE;
    r->id = s->hist_next;
    return r;
}

static JIM_COLD void hist_made(tape_state *s, hist_rec *r, uint8_t kind, const char *name)
{
    r->kind = kind;
    if (jim_history_step(s->history, r->id, name) != 0) {
        r->kind = HK_NONE; /* refused: kept nowhere, so not here either */
    }
    s->hist_next++;
}

static JIM_COLD void hist_step(tape_state *s)
{
    const window *w = s->win;
    if (!w || !w->hist_n || s->loading) {
        return;
    }
    tables *base = hist_base(w);
    if (s->hist_freed) { /* a step left: what only it kept goes (with a song: once the storage has the tables again) */
        s->hist_freed = 0;
        s->reclaim_gen = s->table_gen - 1u;
        s->win->committed_gen = s->table_gen - 1u;
    }
    if (s->hist_fresh) { /* the tape begins again: the tables as they are, the steps kept before them gone */
        const uint32_t g = s->table_gen;
        if (!tables_take(s, base)) {
            return;
        }
        for (uint32_t i = 0; i < w->hist_n; i++) {
            hist_recs(w)[i].kind = HK_NONE;
        }
        (void)jim_history_wipe(s->history); /* and from the core's list: nothing there to go back to */
        s->reclaim_gen = s->table_gen - 1u; /* what only they kept goes (hist_freed's) */
        s->win->committed_gen = s->table_gen - 1u;
        s->hist_gen = g;
        s->hist_semis = s->semis;
        s->hist_fresh = 0;
        return;
    }
    if (s->semis != s->hist_semis && s->quiet >= HIST_SETTLE) { /* the speed, once its turns rest */
        hist_rec *r = hist_take(s);
        r->semis[0] = s->hist_semis;
        r->semis[1] = s->semis;
        r->need = 0;
        s->hist_semis = s->semis;
        hist_made(s, r, HK_SPEED, "speed");
    }
    if (s->table_gen == s->hist_gen || s->rec_open || recording(s) || s->transport == COUNTING ||
        (s->edit == ED_SLIDE && s->quiet < HIST_SETTLE)) {
        return; /* nothing new; a take still going (its passes are one step); a slide still moving */
    }
    const uint32_t g = s->table_gen;
    const int same = tables_now_same(s, base);
    if (g != s->table_gen) {
        return; /* changed while read: the next pass */
    }
    if (same) {
        s->hist_gen = g; /* nothing the tables hold changed (the pool's top brought down) */
        return;
    }
    hist_rec *r = hist_take(s);
    if (!tables_take(s, &r->was[1])) {
        return; /* changed while copied: the next pass (this record kept nothing) */
    }
    tables_copy(&r->was[0], base);
    const uint32_t a = tables_need(&r->was[0]), b = tables_need(&r->was[1]);
    r->need = a > b ? a : b;
    tables_copy(base, &r->was[1]);
    s->hist_gen = g;
    char name[JIM_NAME_MAX + 1u];
    hist_name(s, name);
    hist_made(s, r, HK_TABLES, name);
}

/* Every main-loop pass (E303): what the storage answered; then one request at most: the chunk the head is about to
 * reach; else a chunk to keep; else the nearest chunk wanted; else the table, once every chunk it names is kept. */
static JIM_COLD void background(void *state)
{
    tape_state *s = state;
    window *w = s->win;
    if (s->tracks && s->tracks->stereo != s->stereo) { /* E353: the stereo pairs, till the core has them (a load) */
        (void)jim_tracks_link(s->svc, s->stereo);
    }
    if (!w) {
        return;
    }
    if (!w->song) {
        hist_step(s); /* issue #127: a step, before a reclaim measures what the steps keep */
        reclaim_step(s); /* issue #80: every chunk has its slot, nothing to keep */
        stems_step(s);
        return;
    }
    const jim_tracks_song *song = s->svc->song;
    w->pass++;
    if (!song->ready) {
        if (w->phase != W_WAIT) {
            window_reset(s);
        }
        return;
    }
    if (w->phase == W_WAIT) { /* the song is there: its table */
        w->seen_done = song->done;
        w->pending_no = song->asked;
        w->phase = W_TABLE;
        ask_sent(s, jim_tracks_table(s->svc, w->table_at, TABLE_MAX), OP_TABLE, 0, 0);
        return;
    }
    if (w->pending) {
        w->pending = 0;
        if (song->asked != w->pending_no) {
            w->note[w->pending_no % ASKS] = w->pending_note;
        } else {
            ask_undo(s, &w->pending_note);
        }
    }
    while (w->seen_done != song->done) {
        ask_done(s, &w->note[w->seen_done % ASKS], song->result[w->seen_done % JIM_SONG_RESULTS]);
        w->seen_done++;
    }
    if (w->phase == W_APPLY && !s->apply) {
        w->committed_gen = s->table_gen;
        w->phase = W_RUN;
    }
    if (w->phase != W_RUN) {
        return;
    }
    hist_step(s); /* issue #127: a step, before a reclaim measures what the steps keep */
    reclaim_step(s); /* issue #80: before the wants, so the slots it empties are mapped again from empty */
    const uint32_t top = s->pool_top; /* read before rec_open: closed after it, everything below is final */
    const int closed = !s->rec_open;
    const uint32_t fade = FADE << s->rec_wide; /* E353: a pair's last FADE frames are twice the pool samples */
    w->final = closed ? top : top > fade ? top - fade : 0u;
    wants(s, top);
    stems_step(s); /* issue #78: the chunk the stems wait for wanted too */
    if (w->pending) {
        return;
    }
    const int waiting = w->bad && (int32_t)(w->pass - w->retry_pass) < 0;
    if (w->best_d < NEAR && ask_fetch(s)) {
        return;
    }
    if (!waiting && ask_keep(s, closed)) {
        return;
    }
    if (w->best_d < 0xFFu && ask_fetch(s)) {
        return;
    }
    if (!waiting && !w->dirty && !w->keeping && !w->committing && closed && s->table_gen != w->committed_gen &&
        w->pass - w->commit_pass >= COMMIT_PASSES) {
        (void)ask_commit(s);
    }
}

/* The descriptor's controls. */
#define TAPE_ENDLESS ((1u << P_SCRUB) | (1u << P_LOOP_END) | (1u << P_SPEED) | (1u << P_SLIDE) | (1u << P_LOOP_START) | \
                      (1u << P_STEPS) | (1u << P_ZOOM))
#define TAPE_PARAMS                                                                                                    \
    {                                                                                                                  \
        { "scrub", 0 }, { "loop end", 0 }, { "speed", 16384 }, { "rec level", Q15_MAX }, { "slide take", 0 },          \
            { "loop start", 0 }, { "speed jump", 16384 }, { "zoom", 0 },                                               \
    }
#define TAPE_TAPS { 0, "count in", 0, "bounce", 0, "loop overdub", 0, 0 }
#define TAPE_HELP { "playing: hold rec to record", "loop's end ends a recording", \
                    "hold a track key, press its pair's:", "a stereo pair (1-2, 3-4, 5-6, 7-8)" }

const jim_module jim_engine_tape = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_TAPE,
    .id = "org.jimos.tape",
    .name = "tape",
    .state_size = sizeof(tape_state),
    .state_align = _Alignof(tape_state),
    .state_version = SETTINGS_VERSION,
    .save = save,
    .load = load,
    .bulk_size = 40u * 1024u * 1024u, /* the window: at most 7.5 minutes of mono audio in the memory (tape.md) */
    .background = background, /* E303: the window follows the head; what was recorded goes to the storage */
    .keys = JIM_MKEY_BIT(JIM_MKEY_REC) | JIM_MKEY_BIT(JIM_MKEY_PLAY) | JIM_MKEY_BIT(JIM_MKEY_STOP) |
            JIM_MKEY_BIT(JIM_MKEY_LEFT) | JIM_MKEY_BIT(JIM_MKEY_RIGHT) |
            JIM_MKEY_BIT(JIM_MKEY_T1) | JIM_MKEY_BIT(JIM_MKEY_T2) | JIM_MKEY_BIT(JIM_MKEY_T3) |
            JIM_MKEY_BIT(JIM_MKEY_T4) | JIM_MKEY_BIT(JIM_MKEY_LIFT) | JIM_MKEY_BIT(JIM_MKEY_DROP) |
            JIM_MKEY_BIT(JIM_MKEY_SPLIT) | JIM_MKEY_BIT(JIM_MKEY_S1) | JIM_MKEY_BIT(JIM_MKEY_S2) |
            JIM_MKEY_BIT(JIM_MKEY_S3) | JIM_MKEY_BIT(JIM_MKEY_S4) | JIM_MKEY_BIT(JIM_MKEY_S5) |
            JIM_MKEY_BIT(JIM_MKEY_S6) | JIM_MKEY_BIT(JIM_MKEY_S7) | JIM_MKEY_BIT(JIM_MKEY_S8) |
            JIM_MKEY_BIT(JIM_MKEY_SHIFT),
    .endless = TAPE_ENDLESS,
    .params = TAPE_PARAMS,
    .taps = TAPE_TAPS,

    .help = TAPE_HELP, /* notes only: the host shows the controls and keys (ui-kit.md) */
    .key_help = key_help, /* E104: help shows each key's icon; m1 and m2 aren't settled yet (the owner) */
    .settings = tape_settings,
    .setting = setting,
    .init = init,
    .handle_event = handle_event,
    .process = process,
    .tracks = TRACKS,
    .draw = draw,
    .animating = animating,
};
