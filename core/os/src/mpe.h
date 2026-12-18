/*
 * MIDI as it arrives, made into the events the core plays (E313, E314): the USB edge's one translation, and
 * nothing else (no state of the OS, no hardware: tests/test_mpe.c plays streams through it).
 *
 * A plain stream: notes, the pitch bend and controller 123 (all notes off), as jim/module.h's midi service
 * promises. MPE (MIDI Polyphonic Expression, the MIDI Association's specification, 2018): once the controller
 * declares a zone, each member channel is one note with its own bend, pressure and timbre: the note's id is the
 * channel (an upper zone's: the channel plus one), and those three are JIM_EVENT_EXPRESSION. The table is in jim/module.h, at the midi service.
 */
#ifndef JIM_OS_MPE_H
#define JIM_OS_MPE_H

#include "jim/module.h"

#define JIM_MPE_EVENTS 4u /* a member channel's note on: the note, and its bend, pressure and timbre as they stand */

typedef struct jim_mpe {
    uint8_t members;      /* the lower zone's member channels (channels 1..members; channel 0 its master); 0: none */
    uint8_t upper;        /* the upper zone's, counted down from channel 14 (channel 15 its master); 0: none */
    uint8_t rpn_msb[16];  /* the registered parameter each channel has selected (0x7F: none) */
    uint8_t rpn_lsb[16];
    uint16_t bent;        /* bit n: channel n's bend arrived since the zone was made */
    uint16_t pressed;     /* its pressure */
    uint16_t timbred;     /* its controller 74 */
    int16_t bend[16];     /* each channel's, as the event has it */
    int16_t pressure[16];
    int16_t timbre[16];
} jim_mpe;

typedef struct jim_mpe_result {
    uint8_t count;        /* events for the instrument the keyboard plays, in order */
    uint8_t all_off;      /* every note MIDI started ends (controller 123, or the zone changed) */
    uint8_t zone_changed; /* `members` or `upper` is new */
    int8_t note_range;    /* -1: nothing; else the expression's note bend range asked for, semitones (0..96) */
    jim_event event[JIM_MPE_EVENTS];
} jim_mpe_result;

void jim_mpe_init(jim_mpe *mpe);
/* One message (a status byte under 0xF0, data bytes 0..127): what it is for the core. */
void jim_mpe_take(jim_mpe *mpe, uint8_t status, uint8_t data1, uint8_t data2, jim_mpe_result *out);

#endif
