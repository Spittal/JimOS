/*
 * wheel's tests (docs/modules.md, "Testing"): the midi service's example against a midi service made here (a state
 * filled by hand, a `send` that writes down what was asked). The same on the Mac and in the Blackfin simulator.
 */
#include "jim/engines/wheel.h"
#include "support/test.h"

static jim_midi_status status;
static struct {
    uint32_t kind, channel, number;
    int32_t value;
} sent[8];
static unsigned sends;
static int refuse;

static int send(const jim_midi_service *midi, uint32_t kind, uint32_t channel, uint32_t number, int32_t value)
{
    (void)midi;
    if (refuse || sends >= 8u) {
        return -1;
    }
    sent[sends].kind = kind;
    sent[sends].channel = channel;
    sent[sends].number = number;
    sent[sends].value = value;
    sends++;
    return 0;
}

static const jim_midi_service service = { &status, send };
static uint64_t memory[8];

static void *fresh(const jim_midi_service *midi)
{
    CHECK(jim_engine_wheel.state_size <= sizeof memory);
    for (uint32_t i = 0; i < sizeof memory / sizeof memory[0]; i++) {
        memory[i] = 0;
    }
    sends = 0;
    refuse = 0;
    const jim_module_config config = { .max_frames = 64u, .midi = midi };
    jim_engine_wheel.init(memory, &config);
    return memory;
}

/* A message arrives, as the core leaves it in the ring. */
static void arrives(uint8_t kind, uint8_t channel, uint8_t number, uint8_t value)
{
    status.queue[status.received % JIM_MIDI_QUEUE] =
        (jim_midi_message){ .frame = status.now, .kind = kind, .channel = channel, .number = number, .value = value };
    status.received = status.received + 1u;
}

/* Two strings the same. */
static int same(const char *a, const char *b)
{
    while (*a && *a == *b) {
        a++, b++;
    }
    return *a == *b;
}

static int shown(void *s, char *text)
{
    return jim_engine_wheel.show(s, WHEEL_PARAM_WHEEL, text, 16);
}

static void its_type(void)
{
    CHECK_EQ_I(jim_engine_wheel.kind, JIM_MODULE_MASTER_SECONDARY);
    CHECK(jim_engine_wheel.process == 0); /* a page only: nothing on the audio path */
    CHECK(jim_engine_wheel.draw == 0);    /* the kit's blocks, from its named parameter */
}

/* Controller 1 on any channel moves the wheel; other controllers and messages from before it opened don't. */
static void a_controller_is_shown(void)
{
    char text[16];
    arrives(JIM_MIDI_CONTROL, 0, 1, 99); /* before init: not this module's */
    void *s = fresh(&service);
    jim_engine_wheel.background(s);
    CHECK_EQ_I(shown(s, text), 0);
    CHECK(same(text, "0"));
    CHECK_EQ_I(jim_engine_wheel.animating(s), 0);
    arrives(JIM_MIDI_CONTROL, 3, 7, 100); /* the volume: not the wheel */
    arrives(JIM_MIDI_NOTE_ON, 0, 60, 100);
    arrives(JIM_MIDI_CONTROL, 3, 1, 64);
    jim_engine_wheel.background(s);
    CHECK_EQ_I(shown(s, text), 64 * 1000 / 127);
    CHECK(same(text, "64"));
    CHECK_EQ_I(jim_engine_wheel.animating(s), 1); /* it moved: the page is drawn */
    status.now += 44100u;
    CHECK_EQ_I(jim_engine_wheel.animating(s), 0); /* and a second later it rests */
    arrives(JIM_MIDI_CONTROL, 0, 1, 127);
    jim_engine_wheel.background(s);
    CHECK_EQ_I(shown(s, text), 1000);
    CHECK(same(text, "127"));
    CHECK_EQ_I(sends, 0); /* reading sends nothing */
}

/* Turned, the wheel goes out as controller 1 on channel 1, kept within 0-127. */
static void a_turn_is_sent(void)
{
    char text[16];
    void *s = fresh(&service);
    const jim_event up = { .type = JIM_EVENT_TURN, .param = WHEEL_PARAM_WHEEL, .value = 5 };
    const jim_event down = { .type = JIM_EVENT_TURN, .param = WHEEL_PARAM_WHEEL, .value = -9 };
    jim_engine_wheel.handle_event(s, &up);
    CHECK_EQ_I(sends, 1);
    CHECK_EQ_I(sent[0].kind, JIM_MIDI_CONTROL);
    CHECK_EQ_I(sent[0].channel, 0);
    CHECK_EQ_I(sent[0].number, 1);
    CHECK_EQ_I(sent[0].value, 5);
    jim_engine_wheel.handle_event(s, &down);
    CHECK_EQ_I(sent[1].value, 0);
    (void)shown(s, text);
    CHECK(same(text, "0"));
}

/* Clicked, middle C goes out, and its note off a quarter of a second of the service's frames later. */
static void a_click_sends_a_note(void)
{
    void *s = fresh(&service);
    const jim_event click = { .type = JIM_EVENT_TAP, .param = WHEEL_TAP_NOTE };
    jim_engine_wheel.handle_event(s, &click);
    CHECK_EQ_I(sends, 1);
    CHECK_EQ_I(sent[0].kind, JIM_MIDI_NOTE_ON);
    CHECK_EQ_I(sent[0].number, 60);
    CHECK_EQ_I(sent[0].value, 100);
    jim_engine_wheel.handle_event(s, &click); /* while it sounds: nothing more */
    jim_engine_wheel.background(s);
    CHECK_EQ_I(sends, 1);
    status.now += 11024u;
    jim_engine_wheel.background(s);
    CHECK_EQ_I(sends, 1);
    status.now += 1u;
    refuse = 1; /* the core's queue full: asked again the next pass */
    jim_engine_wheel.background(s);
    CHECK_EQ_I(sends, 1);
    refuse = 0;
    jim_engine_wheel.background(s);
    CHECK_EQ_I(sends, 2);
    CHECK_EQ_I(sent[1].kind, JIM_MIDI_NOTE_OFF);
    CHECK_EQ_I(sent[1].number, 60);
    jim_engine_wheel.background(s);
    CHECK_EQ_I(sends, 2);
}

/* Without the capability the table is null: the page says so and nothing is asked. */
static void without_the_service(void)
{
    char text[16];
    void *s = fresh(0);
    const jim_event click = { .type = JIM_EVENT_TAP, .param = WHEEL_TAP_NOTE };
    jim_engine_wheel.handle_event(s, &click);
    jim_engine_wheel.background(s);
    CHECK_EQ_I(shown(s, text), -1);
    CHECK(same(text, "no midi"));
    CHECK_EQ_I(jim_engine_wheel.animating(s), 0);
    CHECK_EQ_I(sends, 0);
}

int main(void)
{
    RUN(its_type);
    RUN(a_controller_is_shown);
    RUN(a_turn_is_sent);
    RUN(a_click_sends_a_note);
    RUN(without_the_service);
    return test_summary();
}
