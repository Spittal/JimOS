/*
 * wheel: the example of the midi service (ADR 0020, E313; docs/modules.md, "The services", `midi`).
 *
 * A page on mixer mode's T2 (the type master-secondary, with no process(): a page only, nothing on the audio path)
 * that shows a MIDI keyboard's modulation wheel (controller 1, any channel) as it arrives over USB, and sends two
 * things back out: turning blue sends controller 1 on channel 1, and a blue click sends middle C, on and a quarter
 * of a second later off.
 *
 * What arrives is read in background(), every main-loop pass, with a jim_midi_reader; the note's end is timed by the
 * service's own count of frames (`state->now`), so nothing here keeps time itself. Small on purpose.
 */
#include "jim/engines/wheel.h"

#include "jim/gfx.h"

#define CONTROLLER 1u     /* the modulation wheel */
#define NOTE 60u          /* middle C */
#define VELOCITY 100u
#define NOTE_FRAMES 11025u /* a quarter of a second */
#define SHOWN_FRAMES 22050u /* the page is drawn every frame for half a second after the wheel moved */

typedef struct wheel_state {
    const jim_midi_service *midi; /* the core's table: null without the capability */
    jim_midi_reader in;           /* this module's place in what arrives */
    uint32_t moved_at;            /* the frame the wheel last moved at */
    uint32_t off_at;              /* the frame the note sent ends at */
    uint8_t value;                /* the wheel, 0-127 */
    uint8_t moved;                /* it has moved at all */
    uint8_t sounding;             /* a note was sent and hasn't ended */
} wheel_state;

static JIM_COLD void init(void *state, const jim_module_config *config)
{
    wheel_state *s = state;
    s->midi = config ? config->midi : 0;
    jim_midi_open(&s->in, s->midi);
}

static JIM_COLD void handle_event(void *state, const jim_event *event)
{
    wheel_state *s = state;
    if (!s->midi) {
        return;
    }
    if (event->type == JIM_EVENT_TURN && event->param == WHEEL_PARAM_WHEEL) {
        const int32_t to = s->value + event->value;
        s->value = (uint8_t)(to < 0 ? 0 : to > 127 ? 127 : to);
        s->moved = 1;
        s->moved_at = s->midi->state->now;
        (void)jim_midi_control(s->midi, 0, CONTROLLER, s->value); /* out, on channel 1 */
    } else if (event->type == JIM_EVENT_TAP && event->param == WHEEL_TAP_NOTE && !s->sounding) {
        if (jim_midi_note_on(s->midi, 0, NOTE, VELOCITY) == 0) {
            s->sounding = 1;
            s->off_at = s->midi->state->now + NOTE_FRAMES;
        }
    }
}

/* Every main-loop pass: what arrived since the last one, and the note's end when its time has come. */
static JIM_COLD void background(void *state)
{
    wheel_state *s = state;
    if (!s->midi) {
        return;
    }
    jim_midi_message m;
    while (jim_midi_read(&s->in, &m)) {
        if (m.kind == JIM_MIDI_CONTROL && m.number == CONTROLLER) {
            s->value = m.value;
            s->moved = 1;
            s->moved_at = m.frame;
        }
    }
    if (s->sounding && (int32_t)(s->midi->state->now - s->off_at) >= 0 &&
        jim_midi_note_off(s->midi, 0, NOTE, 0) == 0) { /* refused (too many at once): again next pass */
        s->sounding = 0;
    }
}

/* Nothing of the midi service's state is signalled: the page says when it moves. */
static JIM_COLD int animating(const void *state)
{
    const wheel_state *s = state;
    return s->midi && ((s->moved && s->midi->state->now - s->moved_at < SHOWN_FRAMES) || s->sounding);
}

static JIM_COLD int show(const void *state, uint32_t param, char *text, uint32_t max)
{
    const wheel_state *s = state;
    if (param != WHEEL_PARAM_WHEEL || max < 8u) {
        return -2;
    }
    if (!s->midi) {
        jim_str_copy(text, (int)max, "no midi");
        return -1;
    }
    char number[12];
    jim_decimal(number, s->value);
    jim_str_copy(text, (int)max, number);
    return s->value * 1000 / 127;
}

const jim_module jim_engine_wheel = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_MASTER_SECONDARY,
    .id = "org.jimos.wheel",
    .name = "wheel",
    .state_size = sizeof(wheel_state),
    .state_align = _Alignof(wheel_state),
    .endless = 1u << WHEEL_PARAM_WHEEL,
    .params = { [WHEEL_PARAM_WHEEL] = { "wheel", 0 } },
    .taps = { [WHEEL_TAP_NOTE] = "send c4" },
    .help = { "a midi keyboard's mod wheel, over usb", "turned here, it goes out as controller 1" },
    .init = init,
    .handle_event = handle_event,
    .animating = animating,
    .background = background,
    .show = show,
};
