/* MIDI as it arrives, made into the events the core plays (E313, E314; core/os/src/mpe.c): a plain stream exactly as
 * before there were zones, and an MPE zone's member channels (lower or upper, or both) as notes with ids and their
 * own expression, as jim/module.h's midi service promises. mpe.c compiled here alone: it is the mapping and nothing else. */
#include "../core/os/src/mpe.c"

#include "support/test.h"

static jim_mpe mpe;
static jim_mpe_result got;

static void take(unsigned status, unsigned d1, unsigned d2)
{
    jim_mpe_take(&mpe, (uint8_t)status, (uint8_t)d1, (uint8_t)d2, &got);
}

/* The MPE configuration message: registered parameter 6 on a zone's master channel. */
static void configure(unsigned master, unsigned members)
{
    take(0xB0u | master, 101, 0);
    CHECK_EQ_I(got.count, 0);
    take(0xB0u | master, 100, 6);
    CHECK_EQ_I(got.count, 0);
    take(0xB0u | master, 6, members);
}

/* Event `i` is this: the type, the note, the velocity field, the parameter, the value. */
static void is(unsigned i, int type, int note, int velocity, int param, int value)
{
    CHECK(i < got.count);
    CHECK_EQ_I(got.event[i].type, type);
    CHECK_EQ_I(got.event[i].note, note);
    CHECK_EQ_I(got.event[i].velocity, velocity);
    CHECK_EQ_I(got.event[i].param, param);
    CHECK_EQ_I(got.event[i].value, value);
    CHECK_EQ_I(got.event[i].frame, 0);
}

/* The stream before any zone, on every channel: what E313 promised, and nothing new but poly pressure. */
static void test_plain(void)
{
    jim_mpe_init(&mpe);
    for (unsigned c = 0; c < 16u; c++) {
        take(0x90u | c, 60, 100);
        CHECK_EQ_I(got.count, 1);
        is(0, JIM_EVENT_NOTE_ON, 60, 100, 0, 0); /* id 0: a plain note */
        CHECK_EQ_I(JIM_NOTE_ID(&got.event[0]), 0);
        take(0x80u | c, 60, 33);
        CHECK_EQ_I(got.count, 1);
        is(0, JIM_EVENT_NOTE_OFF, 60, 33, 0, 0); /* its release velocity */
        take(0x90u | c, 61, 0); /* a note on at velocity 0 is the note off it means */
        is(0, JIM_EVENT_NOTE_OFF, 61, 0, 0, 0);
        /* the pitch bend: the 14 bits less 8192, times 4, nothing rounded away */
        take(0xE0u | c, 0, 0);
        is(0, JIM_EVENT_BEND, 0, 0, 0, -32768);
        take(0xE0u | c, 0, 0x40);
        is(0, JIM_EVENT_BEND, 0, 0, 0, 0);
        take(0xE0u | c, 0x7F, 0x7F);
        is(0, JIM_EVENT_BEND, 0, 0, 0, 32764);
        take(0xE0u | c, 1, 0x40);
        is(0, JIM_EVENT_BEND, 0, 0, 0, 4);
        /* channel pressure, controller 74, a program change, any other controller: the midi service's readers' */
        take(0xD0u | c, 99, 0);
        CHECK_EQ_I(got.count, 0);
        take(0xB0u | c, 74, 99);
        CHECK_EQ_I(got.count, 0);
        take(0xC0u | c, 5, 0);
        CHECK_EQ_I(got.count, 0);
        take(0xB0u | c, 1, 64);
        CHECK_EQ_I(got.count, 0);
        CHECK_EQ_I(got.all_off, 0);
        take(0xB0u | c, 123, 0); /* all notes off */
        CHECK_EQ_I(got.count, 0);
        CHECK_EQ_I(got.all_off, 1);
        /* poly pressure: that note's pressure, by its number */
        take(0xA0u | c, 60, 127);
        CHECK_EQ_I(got.count, 1);
        is(0, JIM_EVENT_EXPRESSION, 60, 0, JIM_EXPRESS_PRESSURE, 127 * 258);
        CHECK_EQ_I(got.zone_changed, 0);
        CHECK_EQ_I(got.note_range, -1);
    }
    CHECK_EQ_I(mpe.members, 0);
    /* not a channel message, or bytes that aren't data: nothing */
    take(0xF8, 0, 0);
    CHECK_EQ_I(got.count, 0);
    take(0x90, 200, 100);
    CHECK_EQ_I(got.count, 0);
    take(0x90, 60, 128);
    CHECK_EQ_I(got.count, 0);
    take(0x40, 60, 100);
    CHECK_EQ_I(got.count, 0);
    /* a registered parameter that isn't the configuration (pitch bend sensitivity on a plain channel): as before,
     * nothing; nor data entry for a non-registered parameter, or with nothing selected */
    take(0xB0, 101, 0);
    take(0xB0, 100, 0);
    take(0xB0, 6, 12);
    CHECK_EQ_I(got.note_range, -1);
    CHECK_EQ_I(got.zone_changed, 0);
    take(0xB0, 100, 6);
    take(0xB0, 99, 0); /* a non-registered parameter selected: data entry is its */
    take(0xB0, 6, 15);
    CHECK_EQ_I(got.zone_changed, 0);
    CHECK_EQ_I(mpe.members, 0);
    take(0xB3, 101, 0); /* the configuration message on a channel that is no zone's master */
    take(0xB3, 100, 6);
    take(0xB3, 6, 15);
    CHECK_EQ_I(mpe.members, 0);
}

/* A lower zone: the member channels' notes carry the channel as their id; each channel's bend, pressure and
 * controller 74 are its note's. */
static void test_lower_zone(void)
{
    jim_mpe_init(&mpe);
    configure(0, 15);
    CHECK_EQ_I(got.count, 0);
    CHECK_EQ_I(got.zone_changed, 1);
    CHECK_EQ_I(got.all_off, 1); /* what sounded was another zone's */
    CHECK_EQ_I(got.note_range, 48); /* a zone starts with its notes' bend range at 48 semitones */
    CHECK_EQ_I(mpe.members, 15);
    configure(0, 15); /* said again: the same zone, the range again */
    CHECK_EQ_I(got.zone_changed, 0);
    CHECK_EQ_I(got.all_off, 0);
    CHECK_EQ_I(got.note_range, 48);

    /* two notes of the same pitch on channels 2 and 3 */
    take(0x91, 60, 100);
    CHECK_EQ_I(got.count, 1); /* nothing arrived on the channel yet: the note alone */
    is(0, JIM_EVENT_NOTE_ON, 60, 100, 0, 1);
    CHECK_EQ_I(JIM_NOTE_ID(&got.event[0]), 1);
    take(0x92, 60, 90);
    is(0, JIM_EVENT_NOTE_ON, 60, 90, 0, 2);
    /* bent apart: each channel's bend is its note's, id in `velocity`, the same exact scale as the channel bend */
    take(0xE1, 0, 0x50);
    CHECK_EQ_I(got.count, 1);
    is(0, JIM_EVENT_EXPRESSION, JIM_NOTE_ALL, 1, JIM_EXPRESS_BEND, (10240 - 8192) * 4);
    take(0xE2, 0, 0x30);
    is(0, JIM_EVENT_EXPRESSION, JIM_NOTE_ALL, 2, JIM_EXPRESS_BEND, (6144 - 8192) * 4);
    /* pressure swelling one, and its timbre */
    for (unsigned p = 0; p < 128u; p++) {
        take(0xD2, p, 0);
        CHECK_EQ_I(got.count, 1);
        is(0, JIM_EVENT_EXPRESSION, JIM_NOTE_ALL, 2, JIM_EXPRESS_PRESSURE, (int)(p * 258u));
        take(0xB2, 74, p);
        is(0, JIM_EVENT_EXPRESSION, JIM_NOTE_ALL, 2, JIM_EXPRESS_TIMBRE, (int)(p * 258u));
    }
    /* poly pressure on a member channel: its note's, by its id */
    take(0xA1, 60, 64);
    is(0, JIM_EVENT_EXPRESSION, 60, 1, JIM_EXPRESS_PRESSURE, 64 * 258);
    /* each note off is its own */
    take(0x81, 60, 20);
    is(0, JIM_EVENT_NOTE_OFF, 60, 20, 0, 1);
    take(0x92, 60, 0);
    is(0, JIM_EVENT_NOTE_OFF, 60, 0, 0, 2);

    /* the next note on a channel starts where the channel stands: each kind that ever arrived, marked as its start */
    take(0x92, 64, 80);
    CHECK_EQ_I(got.count, 4);
    is(0, JIM_EVENT_NOTE_ON, 64, 80, 0, 2);
    is(1, JIM_EVENT_EXPRESSION, 64, 2, JIM_EXPRESS_BEND | JIM_EXPRESS_START, (6144 - 8192) * 4);
    is(2, JIM_EVENT_EXPRESSION, 64, 2, JIM_EXPRESS_PRESSURE | JIM_EXPRESS_START, 127 * 258);
    is(3, JIM_EVENT_EXPRESSION, 64, 2, JIM_EXPRESS_TIMBRE | JIM_EXPRESS_START, 127 * 258);
    take(0x91, 65, 80); /* channel 2: a bend arrived, a poly pressure isn't the channel's */
    CHECK_EQ_I(got.count, 2);
    is(1, JIM_EVENT_EXPRESSION, 65, 1, JIM_EXPRESS_BEND | JIM_EXPRESS_START, (10240 - 8192) * 4);
    take(0x9F, 66, 80); /* the last member channel, 16 */
    CHECK_EQ_I(got.count, 1);
    is(0, JIM_EVENT_NOTE_ON, 66, 80, 0, 15);

    /* the master channel: its notes and its bend are the whole instrument's, plain; its pressure and controller 74
     * every note's */
    take(0x90, 48, 70);
    is(0, JIM_EVENT_NOTE_ON, 48, 70, 0, 0);
    take(0xE0, 0x7F, 0x7F);
    is(0, JIM_EVENT_BEND, 0, 0, 0, 32764);
    take(0xD0, 50, 0);
    is(0, JIM_EVENT_EXPRESSION, JIM_NOTE_ALL, 0, JIM_EXPRESS_PRESSURE, 50 * 258);
    take(0xB0, 74, 10);
    is(0, JIM_EVENT_EXPRESSION, JIM_NOTE_ALL, 0, JIM_EXPRESS_TIMBRE, 10 * 258);
    take(0xB0, 123, 0);
    CHECK_EQ_I(got.all_off, 1);

    /* the notes' bend range: registered parameter 0 on a member channel; on the master it is the instrument's,
     * which a plain stream never set either */
    take(0xB1, 101, 0);
    take(0xB1, 100, 0);
    take(0xB1, 6, 12);
    CHECK_EQ_I(got.note_range, 12);
    CHECK_EQ_I(got.count, 0);
    take(0xB1, 6, 127); /* no more than the expression can have */
    CHECK_EQ_I(got.note_range, 96);
    take(0xB0, 101, 0);
    take(0xB0, 100, 0);
    take(0xB0, 6, 12);
    CHECK_EQ_I(got.note_range, -1);

    /* the zone ends: plain again, what the channels held forgotten */
    configure(0, 0);
    CHECK_EQ_I(got.zone_changed, 1);
    CHECK_EQ_I(got.all_off, 1);
    CHECK_EQ_I(got.note_range, -1);
    CHECK_EQ_I(mpe.members, 0);
    take(0x92, 64, 80);
    CHECK_EQ_I(got.count, 1);
    is(0, JIM_EVENT_NOTE_ON, 64, 80, 0, 0);
    take(0xE2, 0, 0x50);
    is(0, JIM_EVENT_BEND, 0, 0, 0, (10240 - 8192) * 4);
    configure(0, 15);
    take(0x92, 64, 80); /* a new zone: nothing arrived on the channel yet */
    CHECK_EQ_I(got.count, 1);
}

/* A smaller zone leaves the channels above it plain; an upper zone takes its member channels from the lower one. */
static void test_zones(void)
{
    jim_mpe_init(&mpe);
    configure(0, 4);
    CHECK_EQ_I(mpe.members, 4);
    take(0x94, 60, 100);
    is(0, JIM_EVENT_NOTE_ON, 60, 100, 0, 4);
    take(0x95, 60, 100); /* channel 6: not in the zone */
    is(0, JIM_EVENT_NOTE_ON, 60, 100, 0, 0);
    take(0xE5, 0, 0x50);
    is(0, JIM_EVENT_BEND, 0, 0, 0, (10240 - 8192) * 4);
    take(0xD5, 50, 0);
    CHECK_EQ_I(got.count, 0);
    configure(0, 99); /* more than there are: fifteen */
    CHECK_EQ_I(mpe.members, 15);
    CHECK_EQ_I(got.zone_changed, 1);
    configure(15, 5); /* an upper zone of five: channels 11-15 are its, the lower zone keeps 2-10 */
    CHECK_EQ_I(mpe.members, 9);
    CHECK_EQ_I(mpe.upper, 5);
    CHECK_EQ_I(got.zone_changed, 1);
    CHECK_EQ_I(got.note_range, 48);
    take(0x99, 60, 100);
    is(0, JIM_EVENT_NOTE_ON, 60, 100, 0, 9);
    take(0x9A, 60, 100); /* the upper zone's first member, channel 11: its id the channel's number */
    is(0, JIM_EVENT_NOTE_ON, 60, 100, 0, 11);
    configure(0, 12); /* the lower zone said again, larger: the upper one gives way */
    CHECK_EQ_I(mpe.members, 12);
    CHECK_EQ_I(mpe.upper, 2);
    configure(15, 15); /* the whole keyboard an upper zone: no lower zone */
    CHECK_EQ_I(mpe.members, 0);
    CHECK_EQ_I(got.zone_changed, 1);
    configure(15, 0); /* the upper zone ends: a change, though the lower zone was none before and after */
    CHECK_EQ_I(mpe.members, 0);
    CHECK_EQ_I(mpe.upper, 0);
    CHECK_EQ_I(got.zone_changed, 1);
    CHECK_EQ_I(got.all_off, 1);
    configure(15, 0);
    CHECK_EQ_I(got.zone_changed, 0);
    configure(0, 15);
    CHECK_EQ_I(mpe.members, 15);
    CHECK_EQ_I(mpe.upper, 0);
}

/* An upper zone: its member channels, counted down from channel 15, are notes as a lower zone's are, their ids the
 * channel's number; channel 16 is its master. Beside a lower zone, the two zones' ids never meet. */
static void test_upper_zone(void)
{
    jim_mpe_init(&mpe);
    configure(15, 3); /* channels 13-15 */
    CHECK_EQ_I(mpe.upper, 3);
    CHECK_EQ_I(mpe.members, 0);
    CHECK_EQ_I(got.zone_changed, 1);
    CHECK_EQ_I(got.all_off, 1);
    CHECK_EQ_I(got.note_range, 48);
    take(0x9B, 60, 100); /* channel 12: below the zone, plain */
    is(0, JIM_EVENT_NOTE_ON, 60, 100, 0, 0);
    take(0x9C, 60, 100); /* channel 13 */
    is(0, JIM_EVENT_NOTE_ON, 60, 100, 0, 13);
    take(0x9E, 62, 90); /* channel 15 */
    is(0, JIM_EVENT_NOTE_ON, 62, 90, 0, 15);
    /* each member's bend, pressure and timbre are its note's */
    take(0xEC, 0, 0x50);
    is(0, JIM_EVENT_EXPRESSION, JIM_NOTE_ALL, 13, JIM_EXPRESS_BEND, (10240 - 8192) * 4);
    take(0xDE, 40, 0);
    is(0, JIM_EVENT_EXPRESSION, JIM_NOTE_ALL, 15, JIM_EXPRESS_PRESSURE, 40 * 258);
    take(0xBE, 74, 20);
    is(0, JIM_EVENT_EXPRESSION, JIM_NOTE_ALL, 15, JIM_EXPRESS_TIMBRE, 20 * 258);
    take(0xAC, 60, 64); /* poly pressure on a member: its note's, by its id */
    is(0, JIM_EVENT_EXPRESSION, 60, 13, JIM_EXPRESS_PRESSURE, 64 * 258);
    take(0x8C, 60, 30);
    is(0, JIM_EVENT_NOTE_OFF, 60, 30, 0, 13);
    /* a note on a channel that was bent starts there */
    take(0x9C, 64, 80);
    CHECK_EQ_I(got.count, 2);
    is(1, JIM_EVENT_EXPRESSION, 64, 13, JIM_EXPRESS_BEND | JIM_EXPRESS_START, (10240 - 8192) * 4);
    /* the master, channel 16: its notes and bend plain; its pressure and controller 74 every note's */
    take(0x9F, 48, 70);
    is(0, JIM_EVENT_NOTE_ON, 48, 70, 0, 0);
    take(0xEF, 0x7F, 0x7F);
    is(0, JIM_EVENT_BEND, 0, 0, 0, 32764);
    take(0xDF, 50, 0);
    is(0, JIM_EVENT_EXPRESSION, JIM_NOTE_ALL, 0, JIM_EXPRESS_PRESSURE, 50 * 258);
    take(0xBF, 74, 10);
    is(0, JIM_EVENT_EXPRESSION, JIM_NOTE_ALL, 0, JIM_EXPRESS_TIMBRE, 10 * 258);
    /* registered parameter 0 on a member: the notes' bend range */
    take(0xBD, 101, 0);
    take(0xBD, 100, 0);
    take(0xBD, 6, 24);
    CHECK_EQ_I(got.note_range, 24);

    /* both zones, the fourteen channels between the masters split: every member's id its own */
    configure(0, 11); /* the lower zone: 2-12; the upper one keeps its three */
    CHECK_EQ_I(mpe.members, 11);
    CHECK_EQ_I(mpe.upper, 3);
    for (unsigned c = 1; c <= 14u; c++) {
        take(0x90u | c, 60, 100);
        is(0, JIM_EVENT_NOTE_ON, 60, 100, 0, (int)(c <= 11u ? c : c + 1u));
    }
    configure(0, 12); /* the lower zone grows into the upper one's: the upper gives way */
    CHECK_EQ_I(mpe.upper, 2);
    take(0x9C, 60, 100); /* channel 13: the lower zone's now */
    is(0, JIM_EVENT_NOTE_ON, 60, 100, 0, 12);
    take(0x9D, 60, 100); /* channel 14: the upper zone's first */
    is(0, JIM_EVENT_NOTE_ON, 60, 100, 0, 14);

    /* the whole keyboard an upper zone: channels 1-15 its members, channel 1 too (its id 1, never 0) */
    configure(15, 15);
    CHECK_EQ_I(mpe.members, 0);
    CHECK_EQ_I(mpe.upper, 15);
    take(0x90, 60, 100);
    is(0, JIM_EVENT_NOTE_ON, 60, 100, 0, 1);
    take(0xE0, 0, 0x50); /* channel 1 a member now: its bend is its note's */
    is(0, JIM_EVENT_EXPRESSION, JIM_NOTE_ALL, 1, JIM_EXPRESS_BEND, (10240 - 8192) * 4);
}

int main(void)
{
    test_print("test_mpe\n");
    RUN(test_plain);
    RUN(test_lower_zone);
    RUN(test_zones);
    RUN(test_upper_zone);
    return test_summary();
}
