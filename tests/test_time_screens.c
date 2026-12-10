/*
 * The Time lane's pages, drawn and read back through the UI kit's record (what `expect ui` will see once the host
 * shows them): the metronome's tempo page, endless's steps and settings, the arpeggiator's settings. On the host, with
 * JIM_TIME_SCREENS set to a directory, each page is also written there as a PPM to look at.
 */
#include "jim/engines/arp.h"
#include "jim/engines/endless.h"
#include "jim/engines/metronome.h"
#include "jim/gfx.h"
#include "jim/ui.h"
#include "support/state_host.h"
#include "support/test.h"

#ifdef JIM_TEST_HOST
#include <stdio.h>
#include <stdlib.h>
#endif

static uint64_t state[2048];
static jim_rgb565 pixels[320 * 160];

static void start(const jim_module *m)
{
    for (unsigned i = 0; i < sizeof state / sizeof state[0]; i++) {
        state[i] = 0;
    }
    host_reset(0, 0, 4); /* ABI 7: the core's state, no ticks: the metronome shows the tempo it asked for */
    const jim_module_config config = { .max_frames = 64, .transport = &host_transport };
    m->init(state, &config);
}

static void send(const jim_module *m, uint8_t type, uint8_t note, uint8_t param, q15 value)
{
    const jim_event e = { .type = type, .note = note, .velocity = type == JIM_EVENT_KEY ? 1 : 100, .param = param,
                          .value = value };
    m->handle_event(state, &e);
}

static void save(const char *name)
{
#ifdef JIM_TEST_HOST
    const char *dir = getenv("JIM_TIME_SCREENS");
    if (!dir) {
        return;
    }
    char path[512];
    snprintf(path, sizeof path, "%s/%s.ppm", dir, name);
    FILE *f = fopen(path, "wb");
    if (!f) {
        return;
    }
    fprintf(f, "P6 320 160 255\n");
    for (int i = 0; i < 320 * 160; i++) {
        const unsigned p = pixels[i];
        const unsigned char rgb[3] = { (unsigned char)((p >> 11) << 3), (unsigned char)(((p >> 5) & 63u) << 2),
                                       (unsigned char)((p & 31u) << 3) };
        fwrite(rgb, 1, 3, f);
    }
    fclose(f);
#else
    (void)name;
#endif
}

static void draw(const jim_module *m, const char *name)
{
    for (int i = 0; i < 320 * 160; i++) {
        pixels[i] = 0;
    }
    const jim_canvas c = { pixels, 320, 160, 320, 0, 0, 0 };
    jim_ui_begin();
    if (m->draw) { /* the metronome's own screen */
        m->draw(state, &c);
    } else { /* endless and the arp: their picture over the core's blocks */
        m->visual(state, &c, 6, 2, 314, 66);
    }
    save(name);
}

static int shows(const char *name, const char *want)
{
    const jim_ui_item *item = jim_ui_find(name);
    const char *got = item ? item->value : "(none)";
    if (!jim_str_equal(got, want)) {
        test_print("     ");
        test_print(name);
        test_print(": got ");
        test_print(got);
        test_print(", wanted ");
        test_print(want);
        test_print("\n");
        return 0;
    }
    return 1;
}

static void test_metronome(void)
{
    const jim_module *m = &jim_engine_metronome;
    start(m);
    draw(m, "metronome");
    CHECK(shows("metronome.bpm", "120.0"));
    CHECK(shows("metronome.meter", "4/4"));
    CHECK(shows("metronome.click", "click: play"));
    send(m, JIM_EVENT_TURN, 0, JIM_METRONOME_PARAM_FINE, -15);
    send(m, JIM_EVENT_PARAM, 0, JIM_METRONOME_PARAM_METER, 6553);
    const jim_action play = { JIM_ACTION_START, 0, 0, 0 }; /* the shell's, for the play key */
    host_post(0, &play);
    draw(m, "metronome_playing");
    CHECK(shows("metronome.bpm", "118.5"));
    CHECK(shows("metronome.meter", "3/4"));
    CHECK(shows("metronome.click", "click on"));
    CHECK_EQ_I(host_state.tempo_x100, 11850);
    CHECK_EQ_I(host_state.clock.beats_per_bar, 3);
    send(m, JIM_EVENT_PARAM, 0, JIM_METRONOME_PARAM_LEVEL, 0);
    draw(m, "metronome_off");
    CHECK(shows("metronome.click", "click off"));
}

static void test_endless(void)
{
    const jim_module *m = &jim_engine_endless;
    start(m);
    draw(m, "endless_empty");
    CHECK(shows("endless.steps", "0/128"));
    CHECK(shows("endless.state", "empty"));
    CHECK(shows("endless.step", "1/16"));
    static const uint8_t tune[] = { 60, 62, 64, 65, 67, 69, 71, 72, 71, 67, 64, 62 };
    for (unsigned i = 0; i < sizeof tune; i++) {
        send(m, JIM_EVENT_NOTE_ON, tune[i], JIM_NOTE_SHIFT, 0);
        if (i == 7) {
            send(m, JIM_EVENT_KEY, 0, JIM_MKEY_RIGHT, 0); /* C5 held two steps */
        }
        send(m, JIM_EVENT_NOTE_OFF, tune[i], JIM_NOTE_SHIFT, 0);
    }
    send(m, JIM_EVENT_PARAM, 0, JIM_ENDLESS_PARAM_SWING, 19661);
    send(m, JIM_EVENT_PARAM, 0, JIM_ENDLESS_PARAM_PATTERN, 8192); /* the 3rd: x... */
    send(m, JIM_EVENT_PARAM, 0, JIM_ENDLESS_PARAM_HOLD, Q15_MAX);
    draw(m, "endless");
    CHECK(shows("endless.steps", "13/128"));
    CHECK(shows("endless.swing", "65%"));
    CHECK(shows("endless.pattern", "x..."));
    CHECK(shows("endless.hold", "on"));
    CHECK(shows("endless.state", "stopped"));
    char block[16]; /* a block's words and gauge: swing 65% is 600 of 1000 along 50-75% */
    CHECK_EQ_I(m->show(state, JIM_ENDLESS_PARAM_SWING, block, sizeof block), 600);
    CHECK(jim_str_equal(block, "65%"));
    m->show(state, JIM_ENDLESS_PARAM_CRANK, block, sizeof block);
    CHECK(jim_str_equal(block, "1 of 13"));
    send(m, JIM_EVENT_NOTE_ON, 62, 0, 0);
    draw(m, "endless_playing");
    CHECK(shows("endless.state", "d4 playing"));
}

static void test_arp(void)
{
    const jim_module *m = &jim_engine_arp;
    start(m);
    send(m, JIM_EVENT_PARAM, 0, JIM_ARP_PARAM_MODE, 16383); /* each */
    send(m, JIM_EVENT_PARAM, 0, JIM_ARP_PARAM_TYPE, 21844); /* +7 +9 -5 */
    send(m, JIM_EVENT_NOTE_ON, 60, 0, 0);
    send(m, JIM_EVENT_NOTE_ON, 64, 0, 0);
    send(m, JIM_EVENT_NOTE_ON, 67, 0, 0);
    draw(m, "arp");
    CHECK(shows("arp.notes", "12"));
    CHECK(shows("arp.step", "1/16"));
    CHECK(shows("arp.mode", "each"));
    CHECK(shows("arp.type", "+7 +9 -5"));
    CHECK(shows("arp.length", "12 ticks"));
    CHECK(shows("arp.dash", "skip"));
    CHECK(shows("arp.swing", "50%"));
    CHECK(shows("arp.hold", "off"));
    char block[16]; /* a block's words and gauge: 12 ticks is the 12th of 64 */
    CHECK_EQ_I(m->show(state, JIM_ARP_PARAM_LENGTH, block, sizeof block), 174);
    CHECK(jim_str_equal(block, "12 ticks"));
}

int main(void)
{
    jim_ui_set_safe((jim_rect){ 0, 0, 320, 160 });
    RUN(test_metronome);
    RUN(test_endless);
    RUN(test_arp);
    return test_summary();
}
