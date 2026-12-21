/* The services (ADR 0020, section 2; jim/module.h's jim_*_service): what a module uses from the OS, each a small table
 * in its config, given only to a module declaring its capability. Private to the core (services.c). The log is log.c's.
 *
 * Each service's state is a struct here that the core keeps current (the main loop from the platform and the signals,
 * the audio path what it decides or measures), read by modules anywhere. Its requests become actions only the core may
 * post (state.h's JIM_ACTION_HOST_*), so the reducer (ADR 0012) stays the one place that decides: a privileged module's
 * table posts them directly, an isolated module's leaves them in its call's queue (isolate.c), and the core takes them
 * after the call if the module declared the capability. */
#ifndef JIM_OS_SERVICES_H
#define JIM_OS_SERVICES_H

#include <stdint.h>

#include "jim/module.h"
#include "state.h"

/* The states, as modules read them. Written by services.c (main loop) but for what the audio path decides or measures
 * (audio.c). */
extern jim_radio_status jim_service_radio;
extern jim_power_status jim_service_power;
extern jim_time_status jim_service_time;
/* The input's: route, monitor and the gains published by the audio path before each chunk (audio.c, from the reducer's),
 * the peak measured there; the cable is the main loop's. */
extern jim_input_status jim_service_input;
/* The output's: the main loop's but the peak, which the audio path measures once a module has been given the service
 * (jim_audio_meter_output). */
extern jim_output_status jim_service_output;
/* The transport's (E257): the audio path's alone, published from the reducer's before each chunk under its serial. */
extern jim_transport_status jim_service_transport;
/* E283: each channel's expression (0 the synth's, 1 the drum's), published by the audio path when one changes. */
extern jim_expression_status jim_service_expression[2];
/* E292: the synth channel's curve and tuning (the state's own copy: the reducer writes it before a chunk, the
 * status points into it). */
extern jim_play_shapes jim_service_play_shapes;
/* The channel whose expression a module of this type reads or shows (0, 1), or -1: none. */
int jim_services_style_channel(uint32_t kind);
/* The screen's and the system's (E258, E259): the main loop's. */
extern jim_screen_status jim_service_screen;
extern jim_system_status jim_service_system;

/* The tracks' (E285): the audio path's. What every module but an isolated multitrack reads: the core's own buffers,
 * `lent` set for each chunk. An isolated multitrack reads the other: its buffers are in its call's exchange
 * (isolate.c's jim_isolated_multitrack), copied to the core's after the call. */
extern jim_tracks_status jim_service_tracks, jim_service_tracks_lent;
/* E357: the send buses, the audio path's (audio.c); an isolated module's call sees its own copy (isolate.c) */
extern jim_sends_status jim_service_sends, jim_service_sends_lent;
extern jim_usb_out_status jim_service_usb_out, jim_service_usb_out_lent; /* issue #124 */
/* The levels' (E356): the audio path's, written once a chunk while measured (audio.c's jim_audio_meter_levels). */
extern jim_levels_status jim_service_levels;
/* The album's (E285): the main loop's (album.c). */
extern jim_album_status jim_service_album;

/* MIDI's (E313). The state: the ring of what arrived and the counts are the main loop's (jim_services_midi_in,
 * jim_services_midi_out), `now` the audio path's (audio.c). The messages modules asked to send: the reducer's to
 * write (state.h's JIM_ACTION_HOST_MIDI_SEND, through jim_state_work's `midi_out`), the main loop's to read. */
extern jim_midi_status jim_service_midi;
extern jim_midi_out jim_service_midi_out;
/* A message from outside (the USB edge: jim/os.h's jim_os_midi), into the midi service's ring as jim/module.h's table
 * says, stamped with the frame count now, or with `frame`, the count when it arrived (issue #73: a platform that
 * caught it on the audio path; a clock's time is its data). One the table doesn't carry is left out. Main loop. */
void jim_services_midi_in(uint8_t status, uint8_t data1, uint8_t data2);
void jim_services_midi_in_at(uint8_t status, uint8_t data1, uint8_t data2, uint32_t frame);
/* E360: whether the recorder asked to name the album since the last call (the album service's name()): the shell opens
 * the entry (albumname.h). Main loop. */
int jim_services_album_name_asked(void);
/* E362: the name the recorder told last (the album service's tell(), cleaned: albumname.h), for its WAV; null until
 * the recorder now put has told one. untold: forgotten, when a recorder is put. Main loop. */
const char *jim_services_album_told(void);
void jim_services_album_untold(void);
/* The next message a module asked to send, as its bytes: 1, or 0 when none waits. Main loop. */
int jim_services_midi_out(uint8_t message[3]);
/* The midi service's counts, kept by the main loop: `sent` more messages were handed to the platform, `dropped` more
 * of the core's own found no room. */
void jim_services_midi_counted(uint32_t sent, uint32_t dropped);

/* At start (jim_os_start): which services this platform has, their states at their starting values. */
void jim_services_init(uint32_t now_ms);
/* Main loop, every pass, after the signals are fed from the shared state: the states kept current from the platform
 * and the signals, the services' own signals fed, their requests carried out. */
void jim_services_tick(uint32_t now_ms);
/* What `m` is given at init: each service it declared (jim_os_module_capabilities) and this platform has, else null. */
void jim_services_config(const jim_module *m, jim_module_config *config);
/* The same for an isolated module (isolate.c's jim_isolate_config): tables whose requests go through its call's queue. */
void jim_services_isolated(const jim_module *m, jim_module_config *config);
/* Issue #127: the place whose background() or idle() the core is calling now (JIM_UNITS: none), so the history
 * service knows whose a step is. */
void jim_services_calling(unsigned unit, unsigned place);

/* E270, E272: a request the core must carry out with its own hands (storage), from an isolated module: what the
 * module's side of the table leaves in its call's queue (isolate.c's jim_isolate_ask, in the module's user mode), and
 * the core takes after the call. `text`: a file's name, a folder or a sample's path, ended by the core before use. */
enum {
    JIM_ASK_STORAGE_LIST = 1, /* p: a jim_storage_entry of the module's; a: the index */
    JIM_ASK_STORAGE_READ,     /* text: the name; p: where to; a: the offset; b: bytes at most */
    JIM_ASK_STORAGE_WRITE,    /* text: the name; p: the data; b: its bytes */
    JIM_ASK_STORAGE_REMOVE,   /* text: the name */
    JIM_ASK_SAMPLES_COUNT,    /* text: the folder */
    JIM_ASK_SAMPLES_ENTRY,    /* text: the folder; p: a jim_sample_entry of the module's; a: the index */
    JIM_ASK_SAMPLES_READ,     /* text: the path; p: where to; a: the frame; b: bytes at most */
    JIM_ASK_PLAY_CURVE,       /* E292: p: a jim_curve of the module's (the expression service's set_curve) */
    JIM_ASK_PLAY_TUNING,      /* p: a jim_tuning of the module's */
    JIM_ASK_SONG_FETCH,       /* E302: the tracks service's song. p: the offset `at`; a: the chunk, bit 31 urgent; b: bytes */
    JIM_ASK_SONG_KEEP,        /* p: at; a: the chunk; b: bytes */
    JIM_ASK_SONG_COMMIT,      /* p: at; a: used_at; b: bytes */
    JIM_ASK_SONG_TABLE,       /* p: at; b: max */
    JIM_ASK_TRACKS_LINK,      /* E353: the tracks service's stereo pairs. a: the bits */
    JIM_ASK_ALBUM_NAME,       /* E360: the album service's name(): the album's name entry opened */
    JIM_ASK_ALBUM_TELL,       /* E362: the album service's tell(). text: the recorder's name */
    JIM_ASK_STORAGE_OPEN,     /* issue #78: a file written as it grows. text: the name; a: its header's bytes */
    JIM_ASK_STORAGE_APPEND,   /* p: the data; b: its bytes */
    JIM_ASK_STORAGE_CLOSE,    /* p: the header (null: dropped) */
    JIM_ASK_HISTORY_STEP,     /* issue #127: the history service's step(). text: its name; a: its id */
    JIM_ASK_HISTORY_WIPE,     /* issue #127: the history service's wipe() */
};
#define JIM_ASK_TEXT 96u /* JIM_SAMPLE_PATH_MAX */
typedef struct jim_ask {
    uint32_t op;
    char text[JIM_ASK_TEXT + 1u];
    void *p;
    uint32_t a, b;
} jim_ask;
/* After an isolated call made from the main loop (isolate.c): `ask` (the core's copy) carried out for `who` if its
 * file was given that service's capability, every pointer checked to be the module's own memory
 * (jim_isolate_owns) and every size bounded; how it went into the service's state of that module. Main loop only. */
void jim_services_ask(const jim_module *who, const jim_ask *ask);
/* The storage requests the modules with privileges made in their background() and idle() calls, carried out: the main
 * loop calls it from its top after those calls (E270). */
void jim_services_asked(void);
/* E272: whether `m` was given the unit's motion (the audio path's main-loop side asks the platform only while a
 * placed module was). 0 at once when no module has it. */
int jim_services_motion(const jim_module *m);
int jim_services_motion_any(void); /* 1: some open module was given it */
/* An isolated call's request, after the call (isolate.c): posted if it is a service's request and `who` declared that
 * service's capability; a transport's as asked by `who`. 0, or -1 refused. Main loop or the audio path. */
struct jim_action;
int jim_services_request(const jim_module *who, const struct jim_action *a);
/* `m` is being unloaded (modules.c): the tables that were its own (the transport's, the system's) are free for the next
 * module, once the others have been taken. Main loop. */
void jim_services_forget(const jim_module *m);
/* The receiver is to be asked how it is now (the input's route became the radio: os.c). */
void jim_services_radio_asked(void);

#endif
