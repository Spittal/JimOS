/* The album's name (albumname.h, E360, E362): the UI kit's text entry over the album's page, lent to the recorder. */
#include "albumname.h"

#include "audio.h"
#include "services.h"
#include "jim/hal.h"
#include "jim/ui.h"

#if defined(__bfin__)
#define SLOW __attribute__((section(".sdram"))) /* main loop only: SDRAM, zeroed at start */
#else
#define SLOW
#endif

static struct {
    jim_ui_text entry;
    uint8_t open;
} naming SLOW;

/* `text` as a name: what it begins with of the characters a name may hold (the entry's sets, a space; a module's may
 * have others), up to JIM_ALBUM_NAME_MAX, its spaces at either end trimmed. */
JIM_COLD void jim_album_name_clean(char out[JIM_ALBUM_NAME_MAX + 1u], const char *text, uint32_t bytes)
{
    uint32_t n = 0, start = 0;
    while (start < bytes && text[start] == ' ') {
        start++;
    }
    for (uint32_t i = start; i < bytes && n < JIM_ALBUM_NAME_MAX; i++) {
        const char ch = text[i];
        if (ch < ' ' || ch > '~') {
            break; /* the end */
        }
        out[n++] = ch;
    }
    while (n && out[n - 1u] == ' ') {
        n--;
    }
    out[n] = 0;
}

JIM_COLD int jim_album_name_open(void)
{
    const char *now = jim_services_album_told(); /* E362: the recorder's, as it told it */
    jim_ui_text_begin(&naming.entry, now && now[0] ? now : JIM_ALBUM_NAME_DEFAULT, (int)JIM_ALBUM_NAME_MAX);
    naming.open = 1;
    jim_hal_log(JIM_LOG_INFO, "album", "naming");
    return 0;
}

JIM_COLD void jim_album_name_close(void)
{
    naming.open = 0;
}

JIM_COLD int jim_album_name_is_open(void)
{
    return naming.open;
}

/* The name typed, given back to the recorder (E362): the album service's `name`, `named` counted; the recorder takes it
 * as its own and tells it back for the WAV. */
JIM_COLD static void keep(const char *text)
{
    uint32_t bytes = 0;
    while (text[bytes]) {
        bytes++;
    }
    jim_album_name_clean(jim_service_album.name, text, bytes);
    jim_service_album.named++;
    char said[JIM_ALBUM_NAME_MAX + 8u];
    jim_str_copy(said, sizeof said, "named ");
    jim_str_append(said, sizeof said, jim_service_album.name);
    jim_hal_log(JIM_LOG_INFO, "album", said);
}

JIM_COLD int jim_album_name_input(const jim_input *event, int shift)
{
    if (!naming.open) {
        return 0;
    }
    const int r = jim_ui_text_input(&naming.entry, event, shift);
    if (r == JIM_UI_TEXT_DONE) {
        naming.open = 0;
        keep(naming.entry.text);
        return 1;
    }
    if (r == JIM_UI_TEXT_CANCEL) {
        naming.open = 0;
        jim_hal_log(JIM_LOG_INFO, "album", "naming left: the name as it was");
        return 1;
    }
    if (r == JIM_UI_TEXT_USED || event->kind == JIM_INPUT_TURN) {
        return 1; /* white and orange turned: nothing (the recorder's trim and level wait) */
    }
    const jim_key key = (jim_key)event->id;
    if ((key >= JIM_KEY_NOTE_0 && key <= JIM_KEY_NOTE_LAST) || key == JIM_KEY_SHIFT || key == JIM_KEY_HELP ||
        key == JIM_KEY_REC || key == JIM_KEY_PLAY || key == JIM_KEY_STOP) {
        return 0; /* the keyboard plays the sound, the transport works, help shows the entry's */
    }
    if ((key >= JIM_KEY_SYNTH && key <= JIM_KEY_MIXER) || key == JIM_KEY_TEMPO || key == JIM_KEY_MIC ||
        key == JIM_KEY_USB) {
        naming.open = 0; /* a key that leaves the page leaves the entry: nothing kept */
        return 0;
    }
    return 1; /* the T keys, the number keys, the encoders' other clicks: the entry's while it shows */
}

JIM_COLD void jim_album_name_draw(const jim_canvas *c, int battery, int charging, int help, int help_scroll)
{
    jim_ui_text_draw(c, &naming.entry, "name the album");
    jim_ui_bar(c, "album", "name", battery, charging, 1, 0); /* a blue click: as it was */
    if (help) {
        jim_ui_hint hints[JIM_UI_TEXT_HINTS];
        jim_ui_hints(c, "album / name", hints, jim_ui_text_hints(hints, "keep it"), help_scroll);
    }
}
