/*
 * MIDI as it arrives, made into the events the core plays (mpe.h). Main loop only.
 */
#include "mpe.h"

#define NO_RPN 0x7Fu
#define SEVEN_BITS(v) ((q15)((v) * 258)) /* 0..127 as 0..32766: a velocity's scale (jim/dsp/voice.h) */

JIM_COLD void jim_mpe_init(jim_mpe *mpe)
{
    *mpe = (jim_mpe){ 0 };
    for (unsigned c = 0; c < 16u; c++) {
        mpe->rpn_msb[c] = mpe->rpn_lsb[c] = NO_RPN;
    }
}

/* Channel `c` is one of the upper zone's member channels: the `upper` below its master, channel 15. */
JIM_COLD static int upper_member(const jim_mpe *mpe, unsigned c)
{
    return mpe->upper && c <= 14u && c + mpe->upper >= 15u;
}

/* The note's id on channel `c`: a member channel's, or 0 (plain). The lower zone's members are 1..members, their id
 * the channel; the upper zone's are counted down from 14, their id the channel plus one. The two zones share the
 * fourteen channels between their masters, so the ids never meet: the lower's are at most 14 - upper, the upper's at
 * least 16 - upper. */
JIM_COLD static unsigned note_id(const jim_mpe *mpe, unsigned c)
{
    if (c >= 1u && c <= mpe->members) {
        return c;
    }
    return upper_member(mpe, c) ? c + 1u : 0u;
}

/* Channel `c` is a zone's: a member channel, or a zone's master (whose pressure and timbre are every note's). */
JIM_COLD static int in_zone(const jim_mpe *mpe, unsigned c)
{
    return note_id(mpe, c) || (c == 0 && mpe->members) || (c == 15u && mpe->upper);
}

JIM_COLD static void put(jim_mpe_result *out, uint8_t type, uint8_t note, uint8_t velocity, uint8_t param, q15 value)
{
    if (out->count < JIM_MPE_EVENTS) {
        out->event[out->count++] = (jim_event){ 0, type, note, velocity, param, value };
    }
}

/* A note's expression: `id` its id, or 0 and the note (JIM_NOTE_ALL: every note). */
JIM_COLD static void express(jim_mpe_result *out, uint8_t id, uint8_t note, uint8_t what, q15 value)
{
    put(out, JIM_EVENT_EXPRESSION, note, id, what, value);
}

/* The zones as the two counts make them: the lower zone gives way to an upper zone declared after it. */
JIM_COLD static void zone(jim_mpe *mpe, unsigned lower, unsigned upper, jim_mpe_result *out)
{
    lower = lower > 15u ? 15u : lower;
    upper = upper > 15u ? 15u : upper;
    if (lower + upper > 14u) { /* fourteen member channels between the two masters; the newer zone keeps its own */
        if (upper != mpe->upper) {
            lower = 14u - (upper > 14u ? 14u : upper);
        } else {
            upper = 14u - (lower > 14u ? 14u : lower);
        }
    }
    if (lower == 15u) {
        upper = 0;
    }
    if (lower != mpe->members || upper != mpe->upper) {
        mpe->members = (uint8_t)lower;
        mpe->upper = (uint8_t)upper;
        mpe->bent = mpe->pressed = mpe->timbred = 0;
        out->zone_changed = 1;
        out->all_off = 1; /* the notes sounding were another zone's */
    }
}

/* A controller's data entry (6) for the registered parameter the channel has selected. */
JIM_COLD static void registered(jim_mpe *mpe, unsigned c, unsigned value, jim_mpe_result *out)
{
    if (mpe->rpn_msb[c] != 0) {
        return;
    }
    if (mpe->rpn_lsb[c] == 6u) { /* the MPE configuration message: on a zone's master channel only */
        if (c == 0) {
            zone(mpe, value, mpe->upper, out);
            if (mpe->members) {
                out->note_range = 48; /* a zone starts with its member channels at 48 semitones */
            }
        } else if (c == 15u) {
            zone(mpe, mpe->members, value, out);
            if (mpe->upper) {
                out->note_range = 48;
            }
        }
    } else if (mpe->rpn_lsb[c] == 0 && note_id(mpe, c)) { /* pitch bend sensitivity, on a member channel: every note's */
        out->note_range = (int8_t)(value > 96u ? 96u : value);
    }
}

JIM_COLD void jim_mpe_take(jim_mpe *mpe, uint8_t status, uint8_t data1, uint8_t data2, jim_mpe_result *out)
{
    const unsigned kind = status & 0xF0u, c = status & 0x0Fu;
    const uint8_t id = (uint8_t)note_id(mpe, c);
    out->count = out->all_off = out->zone_changed = 0;
    out->note_range = -1;
    if (status < 0x80u || status >= 0xF0u || data1 > 127u || data2 > 127u) {
        return;
    }
    switch (kind) {
    case 0x80u: put(out, JIM_EVENT_NOTE_OFF, data1, data2, 0, id); break;
    case 0x90u:
        if (data2 == 0) {
            put(out, JIM_EVENT_NOTE_OFF, data1, 0, 0, id);
            break;
        }
        put(out, JIM_EVENT_NOTE_ON, data1, data2, 0, id);
        if (id) { /* where the hand already is: the note starts there */
            if (mpe->bent >> c & 1u) {
                express(out, id, data1, JIM_EXPRESS_BEND | JIM_EXPRESS_START, mpe->bend[c]);
            }
            if (mpe->pressed >> c & 1u) {
                express(out, id, data1, JIM_EXPRESS_PRESSURE | JIM_EXPRESS_START, mpe->pressure[c]);
            }
            if (mpe->timbred >> c & 1u) {
                express(out, id, data1, JIM_EXPRESS_TIMBRE | JIM_EXPRESS_START, mpe->timbre[c]);
            }
        }
        break;
    case 0xA0u: /* poly pressure: that note's, whatever the channel */
        express(out, id, data1, JIM_EXPRESS_PRESSURE, SEVEN_BITS(data2));
        break;
    case 0xB0u:
        if (data1 == 123u) {
            out->all_off = 1;
        } else if (data1 == 101u) {
            mpe->rpn_msb[c] = data2;
        } else if (data1 == 100u) {
            mpe->rpn_lsb[c] = data2;
        } else if (data1 == 99u || data1 == 98u) { /* a non-registered parameter: data entry isn't ours */
            mpe->rpn_msb[c] = mpe->rpn_lsb[c] = NO_RPN;
        } else if (data1 == 6u) {
            registered(mpe, c, data2, out);
        } else if (data1 == 74u && in_zone(mpe, c)) {
            mpe->timbre[c] = SEVEN_BITS(data2);
            mpe->timbred |= (uint16_t)(1u << c);
            express(out, id, JIM_NOTE_ALL, JIM_EXPRESS_TIMBRE, mpe->timbre[c]);
        }
        break;
    case 0xD0u: /* channel pressure: a member channel's note's, or on a master every note's */
        if (in_zone(mpe, c)) {
            mpe->pressure[c] = SEVEN_BITS(data1);
            mpe->pressed |= (uint16_t)(1u << c);
            express(out, id, JIM_NOTE_ALL, JIM_EXPRESS_PRESSURE, mpe->pressure[c]);
        }
        break;
    case 0xE0u: {
        const q15 bend = (q15)(((int32_t)(data1 | data2 << 7) - 8192) * 4); /* the 14 bits as Q15, exactly */
        if (id) {
            mpe->bend[c] = bend;
            mpe->bent |= (uint16_t)(1u << c);
            express(out, id, JIM_NOTE_ALL, JIM_EXPRESS_BEND, bend);
        } else {
            put(out, JIM_EVENT_BEND, 0, 0, 0, bend);
        }
        break;
    }
    default: break; /* a program change: the midi service's readers' */
    }
}
