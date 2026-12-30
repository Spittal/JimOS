/* The services (ADR 0020, E243-E247, E257-E259; core/os/src/services.c): each given only with its capability and where the
 * platform has it, its state kept current from the platform and the signals, its requests checked and posted as the
 * host's actions (a privileged module's at once, an isolated module's after its call and only with the capability),
 * its signal moving when its state does. services.c compiled here alone, with what it asks of the rest of the core
 * (the audio path's queue, the isolation's, the loader's capabilities) and the platform stubbed; the signals are the
 * core's own (signal.c). */
#include "../core/os/src/services.c"

#include "jim/date.h"
#include "support/test.h"

/* ---- the rest of the core, stubbed ---- */

static uint32_t caps;
uint32_t jim_os_module_capabilities(const jim_module *m)
{
    (void)m;
    return caps;
}

static jim_action posted[16], queued[16]; /* jim_audio_request's, and an isolated call's queue */
static unsigned posts, queue_used;
static int queue_full;

int jim_audio_request_from(uint8_t type, int32_t value, uint8_t from)
{
    if (posts >= 16u || queue_full || !type || type >= JIM_ACTION_HOST_COUNT) {
        return -1;
    }
    posted[posts++] = (jim_action){ type, from, 0, value };
    return 0;
}

int jim_audio_request(uint8_t type, int32_t value)
{
    return jim_audio_request_from(type, value, 0);
}

static int module_privileged;
int jim_os_module_privileged(const jim_module *m)
{
    (void)m;
    return module_privileged;
}
const char *jim_os_capability_name(uint32_t bit)
{
    return bit == JIM_MODFILE_CAP_STORAGE ? "storage" : bit == JIM_MODFILE_CAP_SCREEN_SET ? "screen-set"
           : bit == JIM_MODFILE_CAP_TIME_SET ? "time-set" : 0;
}

static uint32_t module_version;
uint32_t jim_os_module_version(const jim_module *m)
{
    (void)m;
    return module_version;
}

static const jim_module *installed_list[2];
unsigned jim_audio_installed(const jim_module *const **list)
{
    *list = installed_list;
    return 2;
}

static uint32_t mem_fast_free, mem_fast_size, mem_big;
void jim_mem_fast_free(uint32_t *free_bytes, uint32_t *size)
{
    *free_bytes = mem_fast_free;
    *size = mem_fast_size;
}

uint32_t jim_mem_big_largest(void)
{
    return mem_big;
}

int jim_isolate_request(uint8_t type, int32_t value)
{
    if (queue_used >= 16u) {
        return -1;
    }
    queued[queue_used++] = (jim_action){ type, 0, 0, value };
    return 0;
}

/* After an isolated call: its queue handed to the services, as isolate.c's end() does. */
static void call_ended(const jim_module *who)
{
    for (unsigned i = 0; i < queue_used; i++) {
        (void)jim_services_request(who, &queued[i]);
    }
    queue_used = 0;
}

static uint8_t radio_type; /* the reducer's answer for the main loop (jim_audio_radio_request): one waiting, or 0 */
static int32_t radio_value;
int jim_audio_radio_request(uint8_t *type, int32_t *value)
{
    if (!radio_type) {
        return 0;
    }
    *type = radio_type;
    *value = radio_value;
    radio_type = 0;
    return 1;
}

static uint8_t deemphasis_waiting; /* issue #66: the reducer's de-emphasis for the main loop, or 0 */
int jim_audio_radio_deemphasis(uint8_t *us)
{
    if (!deemphasis_waiting) {
        return 0;
    }
    *us = deemphasis_waiting;
    deemphasis_waiting = 0;
    return 1;
}

static int clock_waiting; /* E278: the reducer's answer for the main loop (jim_audio_time_set): one waiting */
static int32_t clock_waiting_value;
int jim_audio_time_set(int32_t *value)
{
    if (!clock_waiting) {
        return 0;
    }
    *value = clock_waiting_value;
    clock_waiting = 0;
    return 1;
}

/* ---- the platform ---- */

typedef struct {
    int has;
    uint16_t freq;
    uint8_t rssi, snr, busy;
    unsigned tunes, seeks, asked, deemphases;
    int seek_up;
    unsigned deemphasis; /* the last the platform took */
} hal_radio_t;
static hal_radio_t hal_radio;

int jim_hal_radio_tune(uint16_t freq)
{
    hal_radio.tunes++;
    hal_radio.freq = freq;
    return hal_radio.has ? 0 : -1;
}

int jim_hal_radio_seek(int up)
{
    hal_radio.seeks++;
    hal_radio.seek_up = up;
    return hal_radio.has ? 0 : -1;
}

int jim_hal_radio_deemphasis(unsigned us)
{
    hal_radio.deemphases++;
    if (!hal_radio.has || (us != 50u && us != 75u)) {
        return -1;
    }
    hal_radio.deemphasis = us;
    return 0;
}

int jim_hal_radio_status(uint16_t *freq, uint8_t *rssi, uint8_t *snr, uint8_t *busy)
{
    if (!hal_radio.has) {
        return -1;
    }
    hal_radio.asked++;
    *freq = hal_radio.freq;
    *rssi = hal_radio.rssi;
    *snr = hal_radio.snr;
    *busy = hal_radio.busy;
    return 0;
}

static int hal_percent, hal_low, hal_usb;
static jim_hal_datetime hal_now;
static int hal_has_clock;

int jim_hal_battery_percent(void)
{
    return hal_percent;
}

static jim_hal_battery hal_battery; /* E483: its capacity 0: no gauge */

int jim_hal_battery_charge(jim_hal_battery *out)
{
    *out = hal_battery;
    return hal_battery.capacity_mah ? 0 : -1;
}

int jim_hal_battery_low(void)
{
    return hal_low;
}

int jim_hal_usb_power(void)
{
    return hal_usb;
}

static uint32_t hal_refresh_count, hal_refresh_us;
uint32_t jim_hal_refreshes(uint32_t *period_us)
{
    if (period_us) {
        *period_us = hal_refresh_us;
    }
    return hal_refresh_count;
}

static int hal_knob = -1;
int jim_hal_volume(void)
{
    return hal_knob;
}

static int cpu_metered;
static uint32_t cpu_total;
int jim_os_cpu_metered(void)
{
    return cpu_metered;
}

uint32_t jim_os_cpu_total(void)
{
    return cpu_total;
}

static unsigned meter_asked;
void jim_audio_meter_output(void)
{
    meter_asked++;
}

static unsigned levels_asked;
void jim_audio_meter_levels(void)
{
    levels_asked++;
}

int jim_hal_clock(jim_hal_datetime *out)
{
    if (!hal_has_clock) {
        return -1;
    }
    *out = hal_now;
    return 0;
}

static unsigned hal_warnings; /* E278: the clock's steps log */
static char hal_said[96];
void jim_hal_log(jim_log_level level, const char *module, const char *text)
{
    (void)module;
    hal_warnings += level == JIM_LOG_WARN;
    jim_str_copy(hal_said, sizeof hal_said, text);
}

/* E278: a clock that takes a set as the unit's does: accepted, landing until the test says so (hal_set_lands), then in
 * the clock; one at a time. */
static jim_hal_datetime hal_set_to;
static unsigned hal_sets;
static int hal_set_landing, hal_set_fails;
int jim_hal_clock_set(const jim_hal_datetime *to)
{
    if (!to) {
        return hal_set_landing ? JIM_CLOCK_SET_PENDING : hal_set_fails ? JIM_CLOCK_SET_FAILED : JIM_CLOCK_SET_ACCEPTED;
    }
    if (hal_set_landing) {
        return JIM_CLOCK_SET_PENDING;
    }
    if (!hal_has_clock) {
        return JIM_CLOCK_SET_FAILED;
    }
    hal_sets++;
    hal_set_to = *to;
    hal_set_landing = 1;
    return JIM_CLOCK_SET_ACCEPTED;
}

static void hal_set_lands(void)
{
    hal_set_landing = 0;
    if (!hal_set_fails) {
        hal_now = hal_set_to;
        hal_now.set = 1;
    }
}

/* ---- E270, E272: what storage, the sample library and the motion ask of the rest of the core ---- */

static int in_audio_path;
int jim_audio_in_path(void)
{
    return in_audio_path;
}

static const jim_motion the_motion = { 1, 2, 3, 4 };
const jim_motion *jim_audio_motion(void)
{
    return &the_motion;
}

/* song.c's, recorded: tests/test_song.c tests the files themselves */
jim_tracks_song jim_service_song;
static struct {
    unsigned calls;
    uint32_t op, chunk, at, bytes, extra;
} song_asked;
int jim_song_ask(uint32_t op, uint32_t chunk, uint32_t at, uint32_t bytes, uint32_t extra)
{
    song_asked.calls++;
    song_asked.op = op;
    song_asked.chunk = chunk;
    song_asked.at = at;
    song_asked.bytes = bytes;
    song_asked.extra = extra;
    jim_service_song.asked++;
    return 0;
}

static int hal_storage = 1; /* the platform has storage */
int jim_hal_storage_info(jim_storage_info *out)
{
    out->ready = 1;
    return hal_storage ? 0 : -1;
}

/* modstore.c's, recorded: tests/test_modstore.c tests the files themselves */
static struct {
    unsigned calls;
    char op, id[65], name[97];
    const void *p;
    uint32_t a, b;
    int32_t answer;
} folder;

static int32_t folder_call(char op, const char *id, const char *name, const void *p, uint32_t a, uint32_t b)
{
    folder.calls++;
    folder.op = op;
    jim_str_copy(folder.id, sizeof folder.id, id ? id : "");
    jim_str_copy(folder.name, sizeof folder.name, name ? name : "");
    folder.p = p;
    folder.a = a;
    folder.b = b;
    return folder.answer;
}

int32_t jim_modstore_list(const char *id, uint32_t index, jim_storage_entry *out, jim_storage_status *status)
{
    status->used = 77;
    return folder_call('l', id, 0, out, index, 0);
}

int32_t jim_modstore_read(const char *id, const char *name, uint32_t offset, void *into, uint32_t max)
{
    return folder_call('r', id, name, into, offset, max);
}

int32_t jim_modstore_write(const char *id, const char *name, const void *data, uint32_t bytes,
                           jim_storage_status *status)
{
    (void)status;
    return folder_call('w', id, name, data, 0, bytes);
}

int32_t jim_modstore_remove(const char *id, const char *name, jim_storage_status *status)
{
    (void)status;
    return folder_call('x', id, name, 0, 0, 0);
}

/* Issue #78: a file written as it grows; `grow_head`: its header's bytes while one is open */
static uint32_t grow_head, grow_drops;
int32_t jim_modstore_open(const char *id, const char *name, uint32_t head_bytes)
{
    const int32_t r = folder_call('o', id, name, 0, head_bytes, 0);
    grow_head = r == 0 ? head_bytes : grow_head;
    return r;
}

int32_t jim_modstore_append(const void *data, uint32_t bytes)
{
    folder_call('a', "", "", data, 0, bytes);
    return (int32_t)bytes;
}

int32_t jim_modstore_close(const char *id, const void *head, jim_storage_status *status)
{
    (void)status;
    const int32_t r = folder_call('c', id, "", head, 0, 0);
    grow_head = r == 1 ? grow_head : 0u;
    return r;
}

uint32_t jim_modstore_head_bytes(void)
{
    return grow_head;
}

void jim_modstore_drop(void)
{
    grow_drops++;
    grow_head = 0;
}

int jim_modstore_id_ok(const char *id)
{
    return id && id[0] != 'B'; /* "BAD..." can't name a folder */
}

/* The call's queue of asks (isolate.c's), and what memory is the module's own */
static jim_ask asks[2];
static unsigned asks_used;
static int asks_open; /* a main-loop call is in progress */
int32_t jim_isolate_ask(uint32_t op, const char *text, void *p, uint32_t a, uint32_t b)
{
    if (!asks_open || asks_used >= 2u) {
        return JIM_STORAGE_NOT_NOW;
    }
    jim_ask *ask = &asks[asks_used++];
    ask->op = op;
    jim_str_copy(ask->text, sizeof ask->text, text ? text : "");
    ask->p = p;
    ask->a = a;
    ask->b = b;
    return JIM_ASKED;
}

static uint8_t own_memory[16384]; /* the module's */
static uint8_t core_memory[64];   /* not the module's */
int jim_isolate_owns(const jim_module *m, const void *p, uint32_t bytes)
{
    (void)m;
    const uintptr_t at = (uintptr_t)p, lo = (uintptr_t)own_memory;
    return at >= lo && at - lo <= sizeof own_memory && bytes <= sizeof own_memory - (at - lo);
}

/* The sample library (store.c's), recorded */
static struct {
    unsigned calls;
    char op, text[97];
    const void *p;
    uint32_t a, b;
} library;
int32_t jim_samples_count(const char *folder_path)
{
    library.calls++;
    library.op = 'c';
    jim_str_copy(library.text, sizeof library.text, folder_path);
    return 5;
}

int jim_samples_entry(const char *folder_path, uint32_t index, jim_sample_entry *out)
{
    library.calls++;
    library.op = 'e';
    jim_str_copy(library.text, sizeof library.text, folder_path);
    library.p = out;
    library.a = index;
    return 0;
}

int32_t jim_samples_read(const char *path, uint32_t frame, void *into, uint32_t max_bytes)
{
    library.calls++;
    library.op = 'r';
    jim_str_copy(library.text, sizeof library.text, path);
    library.p = into;
    library.a = frame;
    library.b = max_bytes;
    return (int32_t)max_bytes;
}

int jim_samples_indexing(void)
{
    return 1;
}

const jim_samples jim_samples_library = { jim_samples_count, jim_samples_entry, jim_samples_read, jim_samples_indexing,
                                          0 };

static const jim_module hum = { .abi_version = JIM_MODULE_ABI_VERSION, .kind = JIM_MODULE_INPUT, .id = "com.example.hum",
                                .name = "hum" };

static const jim_module drone = { .abi_version = JIM_MODULE_ABI_VERSION, .kind = JIM_MODULE_INPUT,
                                  .id = "com.example.drone", .name = "drone" };

static const jim_module bad_id = { .abi_version = JIM_MODULE_ABI_VERSION, .kind = JIM_MODULE_EFFECT,
                                   .id = "BAD/../id", .name = "bad" };

/* The places (audio.c's) and the history (history.c's), recorded: issue #127 */
static const jim_module *slot_module; /* at every place */
const jim_module *jim_os_slot_module(jim_unit unit, unsigned place)
{
    (void)unit;
    (void)place;
    return slot_module;
}

static struct {
    unsigned calls, unit, place;
    const void *module;
    uint16_t id;
    char module_name[13], name[13];
} stepped;
void jim_history_module(const void *module, unsigned unit, unsigned place, uint16_t id, const char *module_name,
                        const char *name)
{
    stepped.calls++;
    stepped.module = module;
    stepped.unit = unit;
    stepped.place = place;
    stepped.id = id;
    jim_str_copy(stepped.module_name, sizeof stepped.module_name, module_name);
    jim_str_copy(stepped.name, sizeof stepped.name, name);
}
static struct {
    unsigned calls, unit, place;
} wiped;
void jim_history_forget(unsigned unit, unsigned place)
{
    wiped.calls++;
    wiped.unit = unit;
    wiped.place = place;
}

/* An isolated call from the main loop, ended: its asks handed to the services, as isolate.c's end() does. */
static void asks_carried(const jim_module *who)
{
    for (unsigned i = 0; i < asks_used; i++) {
        asks[i].text[JIM_ASK_TEXT] = 0;
        jim_services_ask(who, &asks[i]);
    }
    asks_used = 0;
    asks_open = 0;
}

static void fresh(void)
{
    jim_services_forget(&hum); /* the tables that were its own (the transport's, the system's) */
    jim_services_forget(&bad_id);
    jim_services_forget(&drone);
    grow_head = grow_drops = 0;
    in_audio_path = 0;
    hal_storage = 1;
    folder.calls = library.calls = 0;
    folder.answer = 0;
    asks_used = 0;
    asks_open = 0;
    module_version = 0;
    mem_fast_free = mem_fast_size = mem_big = 0;
    hal_refresh_count = hal_refresh_us = 0;
    jim_signals_init();
    jim_services_init(0);
    posts = queue_used = 0;
    queue_full = 0;
    radio_type = 0;
    deemphasis_waiting = 0;
    hal_radio = (hal_radio_t){ .has = 1, .freq = 8750, .rssi = 8, .snr = 2 };
    hal_percent = -1;
    hal_low = 0;
    hal_usb = -1;
    hal_battery = (jim_hal_battery){ 0, 0, 0 };
    hal_has_clock = 0;
    clock_waiting = 0;
    hal_sets = 0;
    hal_set_landing = hal_set_fails = 0;
    hal_knob = -1;
    cpu_metered = 0;
    cpu_total = 0;
    meter_asked = 0;
    jim_services_init(0); /* again: the states as this platform has them */
}

/* ---- the power (E244) ---- */

static void power_only_with_the_capability_and_a_battery(void)
{
    fresh();
    jim_module_config c = { 0 };
    caps = JIM_MODFILE_CAPS & ~JIM_MODFILE_CAP_POWER;
    jim_services_config(&hum, &c);
    CHECK(c.power == 0);
    caps = JIM_MODFILE_CAP_POWER;
    hal_percent = JIM_HAL_NO_BATTERY;
    jim_services_config(&hum, &c);
    CHECK(c.power == 0); /* a platform with no battery at all */
    hal_percent = -1;    /* a battery not read yet (the unit at start) */
    jim_services_config(&hum, &c);
    CHECK(c.power != 0);
    CHECK_EQ_I(c.power->state->percent, -1);
    const jim_power_service *direct = c.power;
    jim_services_isolated(&hum, &c);
    CHECK(c.power == direct); /* read only: the same table isolated */
}

static void power_has_the_gauges_charge(void) /* E483 */
{
    fresh();
    const jim_power_status *p = &jim_service_power;
    jim_services_tick(10);
    CHECK_EQ_I(p->capacity_mah, 0); /* no gauge: nothing known */
    CHECK_EQ_I(p->current_ma, 0);
    hal_battery = (jim_hal_battery){ 1068, 1800, 153 };
    uint32_t rev = jim_signals_revision();
    jim_services_tick(1100);
    CHECK_EQ_I(p->charge_mah, 1068);
    CHECK_EQ_I(p->capacity_mah, 1800);
    CHECK_EQ_I(p->current_ma, 153);
    CHECK(jim_signals_revision() != rev);
    hal_battery.current_ma = -120; /* the current alone moves the signal; negative: out of it */
    rev = jim_signals_revision();
    jim_services_tick(2200);
    CHECK_EQ_I(p->current_ma, -120);
    CHECK(jim_signals_revision() != rev);
    hal_battery = (jim_hal_battery){ -5, 1800, -99999 }; /* a gauge's nonsense stays within the fields */
    jim_services_tick(3300);
    CHECK_EQ_I(p->charge_mah, 0);
    CHECK_EQ_I(p->current_ma, -32767);
    hal_battery.capacity_mah = 0; /* the gauge gone: not known again */
    jim_services_tick(4400);
    CHECK_EQ_I(p->capacity_mah, 0);
}

static void power_follows_the_signals_and_the_platform(void)
{
    fresh();
    const jim_power_status *p = &jim_service_power;
    jim_signal_set(JIM_SIGNAL_BATTERY, 62); /* os.c feeds these from the platform, once a second */
    jim_signal_set(JIM_SIGNAL_CHARGING, 0);
    jim_services_tick(10);
    CHECK_EQ_I(p->percent, 62);
    CHECK_EQ_I(p->charging, 0);
    CHECK_EQ_I(p->low, 0);
    CHECK_EQ_I(p->usb, 0);
    jim_signal_set(JIM_SIGNAL_CHARGING, 1);
    uint32_t rev = jim_signals_revision();
    jim_services_tick(20);
    CHECK_EQ_I(p->charging, 1);
    CHECK_EQ_I(p->usb, 1); /* charging: on USB power, whatever the platform can tell */
    CHECK(jim_signals_revision() != rev); /* its own signal moved: a page showing it is drawn again */
    jim_signal_set(JIM_SIGNAL_CHARGING, 0);
    hal_usb = JIM_HAL_USB_POWER; /* E277: a charger, the battery full: nothing charges, the cable still carries power */
    hal_low = 0;
    jim_services_tick(500);
    CHECK_EQ_I(p->usb, 0); /* the platform is asked once a second */
    rev = jim_signals_revision();
    jim_services_tick(1100);
    CHECK_EQ_I(p->usb, 1);
    CHECK_EQ_I(p->computer, 0);
    CHECK_EQ_I(p->charging, 0);
    CHECK(jim_signals_revision() != rev);
    hal_usb = JIM_HAL_USB_POWER | JIM_HAL_USB_COMPUTER; /* a computer talking on it */
    rev = jim_signals_revision();
    jim_services_tick(2200);
    CHECK_EQ_I(p->usb, 1);
    CHECK_EQ_I(p->computer, 1);
    CHECK(jim_signals_revision() != rev); /* the computer alone moves the signal */
    hal_usb = JIM_HAL_USB_COMPUTER; /* a platform that only hears the traffic: a computer is power */
    jim_services_tick(3300);
    CHECK_EQ_I(p->usb, 1);
    CHECK_EQ_I(p->computer, 1);
    hal_usb = 0; /* the cable out, the gauge still saying it charges (it is read every few seconds) */
    jim_signal_set(JIM_SIGNAL_CHARGING, 1);
    jim_services_tick(4400);
    CHECK_EQ_I(p->usb, 1); /* charging is cable power, whatever the platform reads */
    CHECK_EQ_I(p->computer, 0);
    jim_signal_set(JIM_SIGNAL_CHARGING, 0);
    hal_usb = -1; /* a platform that can't tell, nothing charging */
    jim_services_tick(5500);
    CHECK_EQ_I(p->usb, 0);
    CHECK_EQ_I(p->computer, 0);
    hal_usb = 0;
    hal_low = 1;
    jim_signal_set(JIM_SIGNAL_BATTERY, 2);
    rev = jim_signals_revision();
    jim_services_tick(6600);
    CHECK_EQ_I(p->low, 1);
    CHECK_EQ_I(p->usb, 0);
    CHECK_EQ_I(p->percent, 2);
    CHECK(jim_signals_revision() != rev);
    rev = jim_signals_revision();
    jim_services_tick(7700);
    CHECK_EQ_I(jim_signals_revision(), rev); /* nothing changed: nothing drawn again */
    jim_signal_set(JIM_SIGNAL_BATTERY, 250); /* out of range: kept to 0-100 */
    jim_services_tick(7800);
    CHECK_EQ_I(p->percent, 100);
    jim_signal_set(JIM_SIGNAL_BATTERY, -1);
    jim_services_tick(7900);
    CHECK_EQ_I(p->percent, -1);
}

/* ---- the time (E245) ---- */

static void time_only_with_the_capability(void)
{
    fresh();
    jim_module_config c = { 0 };
    caps = JIM_MODFILE_CAPS & ~JIM_MODFILE_CAP_TIME;
    jim_services_config(&hum, &c);
    CHECK(c.time == 0);
    caps = JIM_MODFILE_CAP_TIME;
    jim_services_config(&hum, &c);
    CHECK(c.time != 0); /* given without a clock too: every platform counts the time since start */
    CHECK_EQ_I(c.time->state->year, 0);
    CHECK_EQ_I(c.time->state->set, 0);
}

static void time_follows_the_clock(void)
{
    fresh();
    const jim_time_status *t = &jim_service_time;
    hal_has_clock = 1;
    hal_now = (jim_hal_datetime){ 2026, 12, 9, 23, 59, 58, 1 };
    jim_services_init(5000); /* the passes' clock needn't start at 0 */
    CHECK_EQ_I(t->year, 2026);
    CHECK_EQ_I(t->month, 12);
    CHECK_EQ_I(t->day, 9);
    CHECK_EQ_I(t->hour, 23);
    CHECK_EQ_I(t->minute, 59);
    CHECK_EQ_I(t->second, 58);
    CHECK_EQ_I(t->weekday, 2); /* a Wednesday */
    CHECK_EQ_I(t->set, 1);
    CHECK_EQ_I(t->day_seconds, 23 * 3600 + 59 * 60 + 58);
    CHECK_EQ_I(t->uptime_s, 0);
    uint32_t rev = jim_signals_revision();
    hal_now.second = 59;
    jim_services_tick(5100); /* within 200 ms: the clock isn't read again */
    CHECK_EQ_I(t->second, 58);
    jim_services_tick(6000);
    CHECK_EQ_I(t->second, 59);
    CHECK_EQ_I(t->uptime_s, 1);
    CHECK_EQ_I(jim_signals_revision(), rev); /* a second: not signalled */
    hal_now = (jim_hal_datetime){ 2026, 12, 10, 0, 0, 0, 1 };
    jim_services_tick(7000);
    CHECK_EQ_I(t->day, 10);
    CHECK_EQ_I(t->weekday, 3);
    CHECK_EQ_I(t->day_seconds, 0);
    CHECK_EQ_I(t->uptime_s, 2);
    CHECK(jim_signals_revision() != rev); /* the minute: a page showing the time is drawn again */
    /* weekdays over a leap day and a year's end */
    static const struct {
        uint16_t y;
        uint8_t m, d, weekday;
    } days[] = { { 2010, 1, 1, 4 }, { 2024, 2, 29, 3 }, { 2024, 3, 1, 4 }, { 2026, 12, 31, 3 }, { 2027, 1, 1, 4 },
                 { 2000, 1, 1, 5 }, { 2099, 12, 31, 3 } };
    for (unsigned i = 0; i < sizeof days / sizeof days[0]; i++) {
        hal_now = (jim_hal_datetime){ days[i].y, days[i].m, days[i].d, 12, 0, 0, 1 };
        jim_services_tick(8000 + 1000 * i);
        CHECK_EQ_I(t->weekday, days[i].weekday);
    }
    /* never set: said, the date still what the clock counts */
    hal_now = (jim_hal_datetime){ 2010, 1, 1, 0, 0, 7, 0 };
    jim_services_tick(20000);
    CHECK_EQ_I(t->set, 0);
    CHECK_EQ_I(t->year, 2010);
    hal_has_clock = 0; /* the clock gone (a platform has one or not; the simulator can take it away) */
    jim_services_tick(21000);
    CHECK_EQ_I(t->year, 0);
    CHECK_EQ_I(t->day_seconds, 0);
    /* the time since start goes on over the passes' clock wrapping (49 days), and over a long pass */
    jim_services_init(0xFFFFF000u);
    jim_services_tick(0xFFFFF000u + 2500u);
    CHECK_EQ_I(t->uptime_s, 2);
    jim_services_tick(0x00000800u); /* wrapped: 6144 ms after the start */
    CHECK_EQ_I(t->uptime_s, 6);
    jim_services_tick(0x00000800u + 3600000u);
    CHECK_EQ_I(t->uptime_s, 3606);
}

/* ---- the radio (E243) ---- */

static void radio_only_with_the_capability_and_a_receiver(void)
{
    fresh();
    jim_module_config c = { 0 };
    caps = 0;
    jim_services_config(&hum, &c);
    CHECK(c.radio == 0); /* not declared: null */
    CHECK_EQ_I(jim_radio_tune(c.radio, 9370), -1); /* the helpers check for null */
    CHECK_EQ_I(jim_radio_seek(c.radio, 1), -1);
    caps = JIM_MODFILE_CAP_RADIO;
    hal_radio.has = 0;
    jim_services_config(&hum, &c);
    CHECK(c.radio == 0); /* declared, but no receiver on this platform: null */
    hal_radio.has = 1;
    jim_services_config(&hum, &c);
    CHECK(c.radio != 0);
    CHECK_EQ_I(c.radio->state->freq_min, 6400);
    CHECK_EQ_I(c.radio->state->freq_max, 10800);
    CHECK_EQ_I(c.radio->state->freq, 0); /* not known until the receiver is asked */
    const jim_radio_service *direct = c.radio;
    jim_services_isolated(&hum, &c);
    CHECK(c.radio != 0 && c.radio != direct);  /* an isolated module's table: its own requests */
    CHECK(c.radio->state == direct->state);    /* the same state */
    c.radio = 0;
    jim_services_isolated(&hum, &c);
    CHECK(c.radio == 0); /* isolating gives nothing that wasn't given */
}

static void radio_requests_checked_and_posted(void)
{
    fresh();
    jim_module_config c = { 0 };
    caps = JIM_MODFILE_CAP_RADIO;
    jim_services_config(&hum, &c);
    CHECK_EQ_I(jim_radio_tune(c.radio, 9370), 0);
    CHECK_EQ_I(posts, 1);
    CHECK_EQ_I(posted[0].type, JIM_ACTION_HOST_RADIO_TUNE);
    CHECK_EQ_I(posted[0].value, 9370);
    CHECK_EQ_I(jim_radio_tune(c.radio, 6399), -1); /* outside the band: refused, nothing posted */
    CHECK_EQ_I(jim_radio_tune(c.radio, 10801), -1);
    CHECK_EQ_I(jim_radio_tune(c.radio, 6400), 0);
    CHECK_EQ_I(jim_radio_tune(c.radio, 10800), 0);
    CHECK_EQ_I(posts, 3);
    CHECK_EQ_I(jim_radio_seek(c.radio, 0), -1); /* neither way */
    CHECK_EQ_I(jim_radio_seek(c.radio, 5), 0);
    CHECK_EQ_I(jim_radio_seek(c.radio, -5), 0);
    CHECK_EQ_I(posted[3].type, JIM_ACTION_HOST_RADIO_SEEK);
    CHECK_EQ_I(posted[3].value, 1);
    CHECK_EQ_I(posted[4].value, -1);
    /* issue #66: the de-emphasis, 50 or 75 us, nothing else */
    CHECK_EQ_I(jim_radio_deemphasis(c.radio, 50), 0);
    CHECK_EQ_I(jim_radio_deemphasis(c.radio, 75), 0);
    CHECK_EQ_I(jim_radio_deemphasis(c.radio, 0), -1);
    CHECK_EQ_I(jim_radio_deemphasis(c.radio, 2), -1); /* the chip's own code for 75 us: not what is asked */
    CHECK_EQ_I(jim_radio_deemphasis(c.radio, 100), -1);
    CHECK_EQ_I(posts, 7);
    CHECK_EQ_I(posted[5].type, JIM_ACTION_HOST_RADIO_DEEMPHASIS);
    CHECK_EQ_I(posted[5].value, 50);
    CHECK_EQ_I(posted[6].value, 75);
    queue_full = 1;
    CHECK_EQ_I(jim_radio_tune(c.radio, 9370), -1); /* the core's queue full: said */
}

static void radio_isolated_requests_need_the_capability(void)
{
    fresh();
    jim_module_config c = { 0 };
    caps = JIM_MODFILE_CAP_RADIO;
    jim_services_config(&hum, &c);
    jim_services_isolated(&hum, &c);
    CHECK_EQ_I(jim_radio_tune(c.radio, 9370), 0);
    CHECK_EQ_I(jim_radio_tune(c.radio, 64), -1); /* checked in the module's own call too */
    CHECK_EQ_I(jim_radio_seek(c.radio, -1), 0);
    CHECK_EQ_I(jim_radio_deemphasis(c.radio, 51), -1); /* issue #66: checked in its call too */
    CHECK_EQ_I(jim_radio_deemphasis(c.radio, 50), 0);
    CHECK_EQ_I(posts, 0);      /* nothing reaches the core during the call */
    CHECK_EQ_I(queue_used, 3); /* only its queue is written */
    call_ended(&hum);
    CHECK_EQ_I(posts, 3);
    CHECK_EQ_I(posted[0].type, JIM_ACTION_HOST_RADIO_TUNE);
    CHECK_EQ_I(posted[0].value, 9370);
    CHECK_EQ_I(posted[1].type, JIM_ACTION_HOST_RADIO_SEEK);
    CHECK_EQ_I(posted[1].value, -1);
    CHECK_EQ_I(posted[2].type, JIM_ACTION_HOST_RADIO_DEEMPHASIS);
    CHECK_EQ_I(posted[2].value, 50);
    const jim_action forged_deemphasis = { JIM_ACTION_HOST_RADIO_DEEMPHASIS, 0, 0, 50 };
    caps = 0; /* the de-emphasis is the radio's too */
    CHECK_EQ_I(jim_services_request(&hum, &forged_deemphasis), -1);
    caps = JIM_MODFILE_CAP_RADIO;
    /* a module that wrote a service's request into its queue without the capability: refused */
    caps = 0;
    const jim_action forged = { JIM_ACTION_HOST_RADIO_TUNE, 0, 0, 9000 };
    CHECK_EQ_I(jim_services_request(&hum, &forged), -1);
    caps = JIM_MODFILE_CAPS & ~JIM_MODFILE_CAP_RADIO; /* every capability but the radio's */
    CHECK_EQ_I(jim_services_request(&hum, &forged), -1);
    /* and no capability lets a module post what is the host's alone */
    caps = JIM_MODFILE_CAPS;
    const jim_action host_only = { JIM_ACTION_HOST_GAIN_APPLIED, 0, 0, 12 };
    CHECK_EQ_I(jim_services_request(&hum, &host_only), -1);
    const jim_action none = { 0, 0, 0, 12000 }; /* not an action at all */
    CHECK_EQ_I(jim_services_request(&hum, &none), -1);
    CHECK_EQ_I(posts, 3);
}

static void radio_state_follows_the_receiver(void)
{
    fresh();
    const uint32_t rev = jim_signals_revision();
    jim_services_tick(10); /* the route isn't the radio: the receiver is left alone */
    CHECK_EQ_I(hal_radio.asked, 0);
    CHECK_EQ_I(jim_service_radio.freq, 0);
    jim_signal_set(JIM_SIGNAL_INPUT_ROUTE, JIM_ROUTE_RADIO);
    jim_services_radio_asked(); /* os.c's route effect */
    CHECK_EQ_I(hal_radio.tunes, 0); /* never tuned: nothing to tune it back to */
    jim_services_tick(20);
    CHECK_EQ_I(hal_radio.asked, 1);
    CHECK_EQ_I(jim_service_radio.freq, 8750);
    CHECK_EQ_I(jim_service_radio.rssi, 8);
    CHECK_EQ_I(jim_service_radio.snr, 2);
    CHECK_EQ_I(jim_service_radio.busy, 0);
    CHECK(jim_signals_revision() != rev); /* its page is drawn again */
    const uint32_t rev2 = jim_signals_revision();
    jim_services_tick(60); /* within 100 ms: not asked again */
    CHECK_EQ_I(hal_radio.asked, 1);
    jim_services_tick(120);
    CHECK_EQ_I(hal_radio.asked, 2);
    CHECK_EQ_I(jim_signals_revision(), rev2); /* the same report: nothing redrawn */
    /* a tune the reducer let through: handed to the platform, the receiver asked at once */
    radio_type = JIM_ACTION_HOST_RADIO_TUNE;
    radio_value = 9370;
    hal_radio.rssi = 45;
    hal_radio.snr = 24;
    jim_services_tick(130);
    CHECK_EQ_I(hal_radio.tunes, 1);
    CHECK_EQ_I(jim_service_radio.freq, 9370);
    CHECK_EQ_I(jim_service_radio.rssi, 45);
    CHECK(jim_signals_revision() != rev2);
    radio_type = JIM_ACTION_HOST_RADIO_SEEK;
    radio_value = -1;
    hal_radio.busy = 1;
    jim_services_tick(140);
    CHECK_EQ_I(hal_radio.seeks, 1);
    CHECK_EQ_I(hal_radio.seek_up, 0);
    CHECK_EQ_I(jim_service_radio.busy, 1);
    /* another input, then the radio again: tuned back where it was */
    jim_signal_set(JIM_SIGNAL_INPUT_ROUTE, JIM_ROUTE_MIC);
    jim_services_tick(1000);
    CHECK_EQ_I(hal_radio.asked, 4); /* not asked while it isn't the input */
    jim_signal_set(JIM_SIGNAL_INPUT_ROUTE, JIM_ROUTE_RADIO);
    jim_services_radio_asked();
    CHECK_EQ_I(hal_radio.tunes, 2);
    CHECK_EQ_I(hal_radio.freq, 9370);
}

/* Issue #66: the de-emphasis starts at 75 us (the receiver's own); one the reducer let through is handed to the
 * platform whatever the route, and is the state's once the platform took it. */
static void radio_deemphasis_handed_on(void)
{
    fresh();
    CHECK_EQ_I(jim_service_radio.deemphasis, 75);
    jim_signal_set(JIM_SIGNAL_INPUT_ROUTE, JIM_ROUTE_MIC); /* not the radio: handed on all the same */
    deemphasis_waiting = 50;
    jim_services_tick(10);
    CHECK_EQ_I(hal_radio.deemphases, 1);
    CHECK_EQ_I(hal_radio.deemphasis, 50);
    CHECK_EQ_I(jim_service_radio.deemphasis, 50);
    deemphasis_waiting = 50; /* what it is already: the platform isn't asked */
    jim_services_tick(20);
    CHECK_EQ_I(hal_radio.deemphases, 1);
    deemphasis_waiting = 75;
    jim_services_tick(30);
    CHECK_EQ_I(hal_radio.deemphasis, 75);
    CHECK_EQ_I(jim_service_radio.deemphasis, 75);
    hal_radio.has = 0; /* a platform that refuses it: the state stays */
    deemphasis_waiting = 50;
    jim_services_tick(40);
    CHECK_EQ_I(hal_radio.deemphases, 3);
    CHECK_EQ_I(jim_service_radio.deemphasis, 75);
}

/* ---- the input (E246) ---- */

/* ---- time-set (E278): the clock's one request ---- */

static void time_set_only_declared_and_with_a_clock(void)
{
    fresh();
    jim_module_config c = { 0 };
    hal_has_clock = 1;
    hal_now = (jim_hal_datetime){ 2029, 6, 13, 9, 21, 22, 1 };
    caps = JIM_MODFILE_CAPS & ~JIM_MODFILE_CAP_TIME_SET; /* reading the time isn't setting it */
    jim_services_config(&hum, &c);
    CHECK(c.time != 0 && c.time_set == 0);
    CHECK_EQ_I(jim_time_set(c.time_set, 2026, 12, 9, 17, 30, 0), -1);
    caps = JIM_MODFILE_CAP_TIME_SET;
    jim_services_config(&hum, &c);
    CHECK(c.time == 0 && c.time_set != 0);
    hal_has_clock = 0; /* a platform without a clock: nothing to set */
    jim_services_config(&hum, &c);
    CHECK(c.time_set == 0);
}

static void time_set_checked_and_posted(void)
{
    fresh();
    jim_module_config c = { 0 };
    hal_has_clock = 1;
    hal_now = (jim_hal_datetime){ 2029, 6, 13, 9, 21, 22, 1 };
    caps = JIM_MODFILE_CAP_TIME_SET;
    jim_services_config(&hum, &c);
    CHECK_EQ_I(jim_time_set(c.time_set, 2026, 12, 9, 17, 30, 5), 0);
    CHECK_EQ_I(posts, 1);
    CHECK_EQ_I(posted[0].type, JIM_ACTION_HOST_TIME_SET);
    CHECK_EQ_I((uint32_t)posted[0].value, jim_date_pack(2026, 12, 9, 17, 30, 5));
    CHECK_EQ_I((uint32_t)posted[0].value >> 17, 6186); /* days from 2010-01-01 (E84: 2026-12-02 is day 6179) */
    /* real dates only, in the range the clock's day count holds */
    static const struct {
        uint16_t y;
        uint8_t mo, d, h, mi, s;
        int ok;
    } tries[] = { { 2011, 1, 1, 0, 0, 0, 1 },     { 2010, 12, 31, 23, 59, 59, 0 }, { 2099, 9, 18, 23, 59, 59, 1 },
                  { 2099, 9, 19, 0, 0, 0, 0 },    { 2100, 1, 1, 0, 0, 0, 0 },      { 2024, 2, 29, 12, 0, 0, 1 },
                  { 2026, 2, 29, 12, 0, 0, 0 },   { 2026, 4, 31, 12, 0, 0, 0 },    { 2026, 13, 1, 12, 0, 0, 0 },
                  { 2026, 0, 1, 12, 0, 0, 0 },    { 2026, 6, 0, 12, 0, 0, 0 },     { 2026, 6, 15, 24, 0, 0, 0 },
                  { 2026, 6, 15, 23, 60, 0, 0 },  { 2026, 6, 15, 23, 59, 60, 0 },  { 2026, 12, 31, 23, 59, 59, 1 } };
    for (unsigned i = 0; i < sizeof tries / sizeof tries[0]; i++) {
        posts = 0;
        CHECK_EQ_I(jim_time_set(c.time_set, tries[i].y, tries[i].mo, tries[i].d, tries[i].h, tries[i].mi, tries[i].s),
                   tries[i].ok ? 0 : -1);
        CHECK_EQ_I(posts, tries[i].ok ? 1 : 0);
    }
    CHECK_EQ_I(jim_time_set(c.time_set, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu), -1);
    /* the platform's own asker (`jimos clock set`): the same check */
    posts = 0;
    CHECK_EQ_I(jim_os_clock_set(2026, 12, 9, 17, 30, 5), 0);
    CHECK_EQ_I(jim_os_clock_set(2026, 2, 30, 17, 30, 5), -1);
    CHECK_EQ_I(posts, 1);
    hal_has_clock = 0;
    CHECK_EQ_I(jim_os_clock_set(2026, 12, 9, 17, 30, 5), -1); /* no clock here */
    hal_has_clock = 1;
    /* isolated: through its call's queue, posted after the call only with the capability, and only a time that packs */
    posts = 0;
    jim_services_isolated(&hum, &c);
    CHECK_EQ_I(jim_time_set(c.time_set, 2027, 1, 2, 3, 4, 5), 0);
    CHECK_EQ_I(jim_time_set(c.time_set, 2027, 2, 29, 3, 4, 5), -1);
    CHECK_EQ_I(posts, 0);
    CHECK_EQ_I(queue_used, 1);
    call_ended(&hum);
    CHECK_EQ_I(posts, 1);
    CHECK_EQ_I((uint32_t)posted[0].value, jim_date_pack(2027, 1, 2, 3, 4, 5));
    posts = 0;
    (void)jim_isolate_request(JIM_ACTION_HOST_TIME_SET, 0);                        /* forged: no date */
    (void)jim_isolate_request(JIM_ACTION_HOST_TIME_SET, (int32_t)(100u << 17));    /* a day in 2010 */
    (void)jim_isolate_request(JIM_ACTION_HOST_TIME_SET, (int32_t)(6186u << 17 | 24u << 12)); /* hour 24 */
    (void)jim_isolate_request(JIM_ACTION_HOST_TIME_SET, (int32_t)(6186u << 17 | 61u)); /* second 61 */
    call_ended(&hum);
    CHECK_EQ_I(posts, 0);
    caps = JIM_MODFILE_CAPS & ~JIM_MODFILE_CAP_TIME_SET; /* a forged one: not declared */
    (void)jim_isolate_request(JIM_ACTION_HOST_TIME_SET, (int32_t)jim_date_pack(2027, 1, 2, 3, 4, 5));
    call_ended(&hum);
    CHECK_EQ_I(posts, 0);
}

/* What the reducer let through is handed to the platform's clock in the main loop; the state follows when it lands. */
static void time_set_handed_to_the_clock(void)
{
    fresh();
    const jim_time_status *t = &jim_service_time;
    hal_has_clock = 1;
    hal_now = (jim_hal_datetime){ 2029, 6, 13, 9, 21, 22, 1 };
    jim_services_init(1000);
    CHECK_EQ_I(t->year, 2029);
    clock_waiting_value = (int32_t)jim_date_pack(2026, 12, 9, 17, 30, 5);
    clock_waiting = 1;
    jim_services_tick(1010);
    CHECK_EQ_I(hal_sets, 1);
    CHECK_EQ_I(hal_set_to.year, 2026);
    CHECK_EQ_I(hal_set_to.month, 12);
    CHECK_EQ_I(hal_set_to.day, 9);
    CHECK_EQ_I(hal_set_to.hour, 17);
    CHECK_EQ_I(hal_set_to.minute, 30);
    CHECK_EQ_I(hal_set_to.second, 5);
    CHECK(jim_str_equal(hal_said, "the clock set to 2026-12-09 17:30:05"));
    CHECK_EQ_I(t->year, 2029); /* landing: the old time still */
    /* another while the first lands: it waits, and the seconds it waited are added (it meant "now" when asked) */
    clock_waiting_value = (int32_t)jim_date_pack(2026, 12, 31, 23, 59, 58);
    clock_waiting = 1;
    jim_services_tick(1020);
    jim_services_tick(2000);
    CHECK_EQ_I(hal_sets, 1);
    uint32_t rev = jim_signals_revision();
    hal_set_lands();
    jim_services_tick(3600); /* landed: read at once, the signal follows; the one waiting handed over, 2.58 s on */
    CHECK_EQ_I(t->year, 2026);
    CHECK_EQ_I(t->hour, 17);
    CHECK_EQ_I(t->set, 1);
    CHECK(jim_signals_revision() != rev);
    CHECK_EQ_I(hal_sets, 2);
    CHECK_EQ_I(hal_set_to.year, 2027); /* 23:59:58 + 3 s: over the minute, the hour, the day and the year */
    CHECK_EQ_I(hal_set_to.month, 1);
    CHECK_EQ_I(hal_set_to.day, 1);
    CHECK_EQ_I(hal_set_to.hour, 0);
    CHECK_EQ_I(hal_set_to.minute, 0);
    CHECK_EQ_I(hal_set_to.second, 1);
    hal_set_lands();
    jim_services_tick(3610);
    CHECK_EQ_I(t->year, 2027);
    /* a set the clock didn't take: the old time stays, nothing more is asked */
    hal_set_fails = 1;
    hal_warnings = 0;
    clock_waiting_value = (int32_t)jim_date_pack(2030, 5, 6, 7, 8, 9);
    clock_waiting = 1;
    jim_services_tick(4000);
    CHECK_EQ_I(hal_sets, 3);
    CHECK_EQ_I(hal_warnings, 0);
    hal_set_lands();
    jim_services_tick(4010);
    CHECK_EQ_I(hal_warnings, 1); /* said in the log */
    jim_services_tick(5000);
    CHECK_EQ_I(t->year, 2027);
    CHECK_EQ_I(hal_sets, 3);
}

static void input_only_with_the_capability(void)
{
    fresh();
    jim_module_config c = { 0 };
    caps = JIM_MODFILE_CAPS & ~JIM_MODFILE_CAP_INPUT;
    jim_services_config(&hum, &c);
    CHECK(c.input == 0);
    CHECK_EQ_I(jim_input_route(c.input, JIM_ROUTE_MIC), -1); /* the helpers take a null service */
    CHECK_EQ_I(jim_input_gain(c.input, 0), -1);
    CHECK_EQ_I(jim_input_monitor(c.input, 1), -1);
    CHECK_EQ_I(jim_input_take(c.input, 1), -1);
    caps = JIM_MODFILE_CAP_INPUT;
    hal_radio.has = 0; /* every platform has the input channel, whatever else it lacks */
    jim_services_config(&hum, &c);
    CHECK(c.input != 0);
    CHECK(c.input->state == &jim_service_input);
    const jim_input_service *direct = c.input;
    jim_services_isolated(&hum, &c);
    CHECK(c.input != 0 && c.input != direct); /* an isolated module: the table whose requests go through its queue */
    CHECK(c.input->state == &jim_service_input); /* the same state */
}

static void input_requests_checked_and_posted(void)
{
    fresh();
    jim_module_config c = { 0 };
    caps = JIM_MODFILE_CAP_INPUT;
    jim_services_config(&hum, &c);
    CHECK_EQ_I(jim_input_route(c.input, JIM_ROUTE_LINE), 0);
    CHECK_EQ_I(jim_input_route(c.input, JIM_ROUTE_NONE), 0);
    CHECK_EQ_I(jim_input_route(c.input, JIM_ROUTES), -1); /* not a route */
    CHECK_EQ_I(jim_input_gain(c.input, -7), 0);
    CHECK_EQ_I(jim_input_gain(c.input, 500), 0); /* out of range: asked, the reducer keeps it within */
    CHECK_EQ_I(jim_input_monitor(c.input, 5), 0);
    CHECK_EQ_I(jim_input_monitor(c.input, 0), 0);
    CHECK_EQ_I(jim_input_take(c.input, 101), 0);
    CHECK_EQ_I(jim_input_take(c.input, -1), -1); /* not an id */
    static const jim_action want[] = {
        { JIM_ACTION_HOST_INPUT_ROUTE, 0, 0, JIM_ROUTE_LINE }, { JIM_ACTION_HOST_INPUT_ROUTE, 0, 0, JIM_ROUTE_NONE },
        { JIM_ACTION_HOST_INPUT_GAIN, 0, 0, -7 },              { JIM_ACTION_HOST_INPUT_GAIN, 0, 0, 500 },
        { JIM_ACTION_HOST_INPUT_MONITOR, 0, 0, 1 },            { JIM_ACTION_HOST_INPUT_MONITOR, 0, 0, 0 },
        { JIM_ACTION_HOST_INPUT_TAKE, 0, 0, 101 },
    };
    CHECK_EQ_I(posts, sizeof want / sizeof want[0]);
    for (unsigned i = 0; i < posts && i < sizeof want / sizeof want[0]; i++) {
        CHECK_EQ_I(posted[i].type, want[i].type);
        CHECK_EQ_I(posted[i].value, want[i].value);
    }
    queue_full = 1;
    CHECK_EQ_I(jim_input_monitor(c.input, 1), -1); /* the core's queue full: the asker hears it */
}

static void input_isolated_requests_need_the_capability(void)
{
    fresh();
    jim_module_config c = { 0 };
    caps = JIM_MODFILE_CAP_INPUT;
    jim_services_config(&hum, &c);
    jim_services_isolated(&hum, &c);
    CHECK_EQ_I(jim_input_route(c.input, JIM_ROUTE_USB), 0);
    CHECK_EQ_I(jim_input_gain(c.input, 12), 0);
    CHECK_EQ_I(jim_input_monitor(c.input, 1), 0);
    CHECK_EQ_I(jim_input_take(c.input, 7), 0);
    CHECK_EQ_I(jim_input_route(c.input, 99), -1); /* refused in the module's own call: nothing queued */
    CHECK_EQ_I(jim_input_take(c.input, -3), -1);
    CHECK_EQ_I(posts, 0); /* only in its call's queue until the call ends */
    CHECK_EQ_I(queue_used, 4);
    call_ended(&hum);
    CHECK_EQ_I(posts, 4);
    CHECK_EQ_I(posted[0].type, JIM_ACTION_HOST_INPUT_ROUTE);
    CHECK_EQ_I(posted[0].value, JIM_ROUTE_USB);
    CHECK_EQ_I(posted[3].type, JIM_ACTION_HOST_INPUT_TAKE);
    CHECK_EQ_I(posted[3].value, 7);
    /* a module that wrote the queue itself, without the capability: nothing posted */
    posts = 0;
    caps = JIM_MODFILE_CAP_RADIO | JIM_MODFILE_CAP_LOG;
    (void)jim_isolate_request(JIM_ACTION_HOST_INPUT_MONITOR, 1);
    (void)jim_isolate_request(JIM_ACTION_HOST_INPUT_GAIN, 80);
    call_ended(&hum);
    CHECK_EQ_I(posts, 0);
    /* and the core's own actions are nobody's to ask, whatever was declared */
    caps = JIM_MODFILE_CAPS;
    (void)jim_isolate_request(JIM_ACTION_HOST_INPUT_SOURCE, 2);
    (void)jim_isolate_request(JIM_ACTION_HOST_GAIN_APPLIED, 80);
    call_ended(&hum);
    CHECK_EQ_I(posts, 0);
}

static void input_cable_follows_the_jacks(void)
{
    fresh();
    const jim_input_status *in = &jim_service_input;
    jim_services_tick(10);
    CHECK_EQ_I(in->cable, 0); /* before the platform can tell */
    jim_signal_set(JIM_SIGNAL_JACKS, JIM_JACK_OUT);
    jim_services_tick(20);
    CHECK_EQ_I(in->cable, 0);
    jim_signal_set(JIM_SIGNAL_JACKS, JIM_JACK_IN | JIM_JACK_OUT);
    jim_services_tick(30);
    CHECK_EQ_I(in->cable, 1);
    jim_signal_set(JIM_SIGNAL_JACKS, 0);
    jim_services_tick(40);
    CHECK_EQ_I(in->cable, 0);
}

/* ---- the output (E247) ---- */

static void output_only_with_the_capability(void)
{
    fresh();
    jim_module_config c = { 0 };
    caps = JIM_MODFILE_CAPS & ~JIM_MODFILE_CAP_OUTPUT;
    jim_services_config(&hum, &c);
    CHECK(c.output == 0);
    CHECK_EQ_I(meter_asked, 0); /* nobody may read the master's level: the audio path doesn't measure it */
    caps = JIM_MODFILE_CAP_OUTPUT;
    jim_services_config(&hum, &c);
    CHECK(c.output != 0);
    CHECK(c.output->state == &jim_service_output);
    CHECK_EQ_I(meter_asked, 1);
    const jim_output_service *direct = c.output;
    jim_services_isolated(&hum, &c);
    CHECK(c.output == direct); /* read only: the same table isolated */
}

/* E356: the levels, read only: given with the capability alone, the same table isolated, and the audio path asked to
 * measure them from the first module given them (audio.c; tests/test_graph.c's test_levels measures them). */
static void levels_only_with_the_capability(void)
{
    fresh();
    levels_asked = 0;
    jim_module_config c = { 0 };
    caps = JIM_MODFILE_CAPS & ~JIM_MODFILE_CAP_LEVELS;
    jim_services_config(&hum, &c);
    CHECK(c.levels == 0);
    CHECK_EQ_I(levels_asked, 0); /* nobody may read them: the audio path doesn't measure them */
    caps = JIM_MODFILE_CAP_LEVELS;
    jim_services_config(&hum, &c);
    CHECK(c.levels != 0);
    CHECK(c.levels->state == &jim_service_levels);
    CHECK_EQ_I(levels_asked, 1);
    CHECK(c.output == 0 && c.tracks == 0 && c.midi == 0); /* nothing else came with it */
    const jim_levels_service *direct = c.levels;
    jim_services_isolated(&hum, &c);
    CHECK(c.levels == direct); /* read only: the same table isolated */
    CHECK_EQ_I(sizeof(jim_levels_status), 4u + 2u + 2u + 2u * JIM_TRACKS_MAX); /* the layout modules compile against */
}

static void output_follows_the_signals_and_the_platform(void)
{
    fresh();
    const jim_output_status *o = &jim_service_output;
    CHECK_EQ_I(o->speaker, 1); /* the speaker plays until a cable says otherwise */
    CHECK_EQ_I(o->cable, 0);
    CHECK_EQ_I(o->volume, -1); /* no knob read here */
    CHECK_EQ_I(o->load, -1);   /* no cycle counter */
    jim_signal_set(JIM_SIGNAL_JACKS, JIM_JACK_OUT); /* os.c: a cable in the output jack, the speaker off */
    jim_signal_set(JIM_SIGNAL_SPEAKER, 0);
    jim_services_tick(10);
    CHECK_EQ_I(o->cable, 1);
    CHECK_EQ_I(o->speaker, 0);
    jim_signal_set(JIM_SIGNAL_JACKS, JIM_JACK_IN);
    jim_signal_set(JIM_SIGNAL_SPEAKER, 1);
    jim_services_tick(20);
    CHECK_EQ_I(o->cable, 0);
    CHECK_EQ_I(o->speaker, 1);
    /* the knob and the load: asked ten times a second; the knob's position is a signal, the load isn't */
    hal_knob = 400;
    cpu_metered = 1;
    cpu_total = 127;
    jim_services_tick(50);
    CHECK_EQ_I(o->volume, -1);
    uint32_t rev = jim_signals_revision();
    jim_services_tick(110);
    CHECK_EQ_I(o->volume, 400);
    CHECK_EQ_I(o->load, 127);
    CHECK(jim_signals_revision() != rev);
    rev = jim_signals_revision();
    cpu_total = 140;
    jim_services_tick(220);
    CHECK_EQ_I(o->load, 140);
    CHECK_EQ_I(jim_signals_revision(), rev); /* the load moving draws nothing again */
    hal_knob = 5000; /* out of range: kept to 0-1000 */
    jim_services_tick(330);
    CHECK_EQ_I(o->volume, 1000);
}

/* ---- the transport (E257) ---- */

static const jim_module seq = { .abi_version = JIM_MODULE_ABI_VERSION, .kind = JIM_MODULE_NOTE, .id = "com.example.seq",
                                .name = "seq" };

static void transport_only_with_the_capability(void)
{
    fresh();
    jim_module_config c = { 0 };
    caps = JIM_MODFILE_CAPS & ~JIM_MODFILE_CAP_TRANSPORT;
    jim_services_config(&hum, &c);
    CHECK(c.transport == 0);
    caps = JIM_MODFILE_CAP_TRANSPORT;
    jim_services_config(&hum, &c);
    CHECK(c.transport != 0);
    CHECK(c.system == 0 && c.screen == 0 && c.screen_set == 0);
    if (!c.transport) {
        return;
    }
    CHECK(c.transport->state == &jim_service_transport);
    CHECK(c.transport->who != 0);
    /* the table is the module's own: the same one each time it is configured (two places hold one module), another
     * module another, with another `who` */
    jim_module_config again = { 0 }, other = { 0 };
    jim_services_config(&hum, &again);
    jim_services_config(&seq, &other);
    CHECK(again.transport == c.transport);
    CHECK(other.transport != 0 && other.transport != c.transport);
    CHECK(other.transport && other.transport->who != c.transport->who);
}

static void transport_requests_checked_and_posted(void)
{
    fresh();
    jim_module_config c = { 0 };
    caps = JIM_MODFILE_CAP_TRANSPORT;
    jim_services_config(&hum, &c);
    const jim_transport_service *t = c.transport;
    const uint8_t who = t->who;
    CHECK_EQ_I(jim_transport_tempo(t, 9000), 0);
    CHECK_EQ_I(jim_transport_meter(t, 7), 0);
    CHECK_EQ_I(jim_transport_rate(t, 98304), 0);
    CHECK_EQ_I(jim_transport_start(t), 0);
    CHECK_EQ_I(jim_transport_stop(t), 0);
    CHECK_EQ_I(jim_transport_arm(t, 2), 0);
    CHECK_EQ_I(jim_transport_record(t, 1), 0);
    CHECK_EQ_I(jim_transport_locate(t, 44100), 0);
    CHECK_EQ_I(jim_transport_groove(t, JIM_GROOVE_LAID_BACK, -30), 0);
    static const struct {
        uint8_t type;
        int32_t value;
    } want[9] = { { JIM_ACTION_SET_TEMPO, 9000 }, { JIM_ACTION_SET_METER, 7 }, { JIM_ACTION_SET_RATE, 98304 },
                  { JIM_ACTION_START, 0 }, { JIM_ACTION_STOP, 0 }, { JIM_ACTION_ARM, 1 }, { JIM_ACTION_RECORD, 1 },
                  { JIM_ACTION_LOCATE, 44100 },
                  { JIM_ACTION_SET_GROOVE, JIM_GROOVE_ACTION(JIM_GROOVE_LAID_BACK, -30) } };
    CHECK_EQ_I(posts, 9);
    for (unsigned i = 0; i < 9 && i < posts; i++) {
        CHECK_EQ_I(posted[i].type, want[i].type);
        CHECK_EQ_I(posted[i].value, want[i].value);
        CHECK_EQ_I(posted[i].from, who); /* who asked: the state's changed_by */
    }
    /* refused where it is asked: nothing posted */
    CHECK_EQ_I(jim_transport_meter(t, 0), -1);
    CHECK_EQ_I(jim_transport_meter(t, 17), -1);
    CHECK_EQ_I(jim_transport_rate(t, 0), -1);
    CHECK_EQ_I(jim_transport_rate(t, 0x80000000u), -1);
    CHECK_EQ_I(jim_transport_tempo(t, 0x80000000u), -1);
    CHECK_EQ_I(jim_transport_locate(t, 0x80000000u), -1);
    CHECK_EQ_I(jim_transport_groove(t, JIM_GROOVE_TYPES, 0), -1);
    CHECK_EQ_I(jim_transport_groove(t, JIM_GROOVE_SWING16, 101), -1);
    CHECK_EQ_I(jim_transport_groove(t, JIM_GROOVE_SWING16, -101), -1);
    CHECK_EQ_I(posts, 9);
    queue_full = 1; /* the core's queue full: the asker hears it */
    CHECK_EQ_I(jim_transport_start(t), -1);
    /* without the service: the helpers refuse */
    CHECK_EQ_I(jim_transport_tempo(0, 12000), -1);
    CHECK_EQ_I(jim_transport_start(0), -1);
}

static void transport_isolated_requests_need_the_capability(void)
{
    fresh();
    jim_module_config c = { 0 }, o = { 0 };
    caps = JIM_MODFILE_CAP_TRANSPORT;
    jim_services_config(&seq, &o); /* another module, not isolated: its table stays the core's own */
    jim_services_config(&hum, &c);
    jim_services_isolated(&hum, &c);
    const jim_transport_service *t = c.transport;
    CHECK(t != 0 && t->state == &jim_service_transport);
    const uint8_t who = t->who;
    CHECK_EQ_I(jim_transport_tempo(t, 14000), 0);
    CHECK_EQ_I(jim_transport_start(t), 0);
    CHECK_EQ_I(jim_transport_locate(t, 5), 0);
    CHECK_EQ_I(jim_transport_meter(t, 99), -1); /* checked in the module's own call too */
    CHECK_EQ_I(posts, 0);      /* nothing reaches the core during the call */
    CHECK_EQ_I(queue_used, 3); /* only its queue is written */
    queued[1].from = 200;      /* the module wrote its queue itself, naming another: the core knows whose call it was */
    call_ended(&hum);
    CHECK_EQ_I(posts, 3);
    CHECK_EQ_I(posted[0].type, JIM_ACTION_SET_TEMPO);
    CHECK_EQ_I(posted[0].value, 14000);
    CHECK_EQ_I(posted[0].from, who);
    CHECK_EQ_I(posted[1].from, who);
    CHECK_EQ_I(posted[2].type, JIM_ACTION_LOCATE);
    CHECK_EQ_I(jim_transport_stop(o.transport), 0); /* the other module's: at once, as itself */
    CHECK_EQ_I(posts, 4);
    CHECK_EQ_I(posted[3].from, o.transport->who);
    /* a request written into the queue without the capability: refused */
    posts = 0;
    caps = JIM_MODFILE_CAPS & ~JIM_MODFILE_CAP_TRANSPORT;
    (void)jim_isolate_request(JIM_ACTION_START, 0);
    (void)jim_isolate_request(JIM_ACTION_SET_TEMPO, 30000);
    call_ended(&hum);
    CHECK_EQ_I(posts, 0);
    /* and from a module the core never gave the service (it holds no table): refused, whatever its file says */
    static const jim_module stranger = { .abi_version = JIM_MODULE_ABI_VERSION, .kind = JIM_MODULE_EFFECT,
                                         .id = "com.example.stranger", .name = "stranger" };
    caps = JIM_MODFILE_CAPS;
    (void)jim_isolate_request(JIM_ACTION_START, 0);
    call_ended(&stranger);
    CHECK_EQ_I(posts, 0);
}

/* A module's own tables (the transport's, the system's): one set a module, kept until it is unloaded, and a freed set
 * taken again only after every other. */
static void own_tables_are_kept_and_given_back(void)
{
    fresh();
    jim_services_forget(&seq);
    static jim_module many[GIVEN + 2u];
    const jim_transport_service *first = 0, *second = 0;
    caps = JIM_MODFILE_CAP_TRANSPORT;
    unsigned given_count = 0;
    for (unsigned i = 0; i < GIVEN + 2u; i++) {
        many[i] = (jim_module){ .abi_version = JIM_MODULE_ABI_VERSION, .kind = JIM_MODULE_EFFECT, .id = "many",
                                .name = "many" };
        jim_module_config c = { 0 };
        jim_services_config(&many[i], &c);
        given_count += c.transport != 0;
        first = i == 0 ? c.transport : first;
        second = i == 1 ? c.transport : second;
        for (unsigned k = 0; k < i && c.transport; k++) { /* each its own `who` */
            jim_module_config was = { 0 };
            jim_services_config(&many[k], &was);
            CHECK(was.transport && was.transport != c.transport && was.transport->who != c.transport->who);
        }
    }
    CHECK_EQ_I(given_count, GIVEN); /* as many as there are sets; a module past them has no transport */
    jim_module_config late = { 0 };
    jim_services_config(&many[GIVEN + 1u], &late);
    CHECK(late.transport == 0);
    jim_services_forget(&many[1]); /* unloaded */
    jim_services_forget(&many[0]);
    jim_services_config(&many[GIVEN + 1u], &late);
    CHECK(late.transport != 0);
    jim_module_config last = { 0 };
    jim_services_config(&many[GIVEN], &last);
    CHECK(last.transport != 0 && last.transport != late.transport);
    CHECK((late.transport == first && last.transport == second) || (late.transport == second && last.transport == first));
    for (unsigned i = 0; i < GIVEN + 2u; i++) {
        jim_services_forget(&many[i]);
    }
}

/* ---- the screen (E258) ---- */

static void screen_only_with_the_capability(void)
{
    fresh();
    jim_module_config c = { 0 };
    caps = JIM_MODFILE_CAPS & ~(JIM_MODFILE_CAP_SCREEN | JIM_MODFILE_CAP_SCREEN_SET);
    jim_services_config(&hum, &c);
    CHECK(c.screen == 0 && c.screen_set == 0);
    caps = JIM_MODFILE_CAP_SCREEN; /* reading it is Open; setting it is another capability */
    jim_services_config(&hum, &c);
    CHECK(c.screen != 0 && c.screen_set == 0);
    CHECK(c.screen && c.screen->state == &jim_service_screen);
    CHECK_EQ_I(jim_screen_set_safe_area(c.screen_set, 1, 1, 1, 1), -1);
    caps = JIM_MODFILE_CAP_SCREEN_SET;
    jim_services_config(&hum, &c);
    CHECK(c.screen == 0 && c.screen_set != 0);
}

static void screen_follows_the_ui_and_the_platform(void)
{
    fresh();
    const jim_screen_status *s = &jim_service_screen;
    jim_ui_set_screen(320, 160);
    jim_ui_set_safe((jim_rect){ 2, 1, 317, 147 });
    hal_refresh_us = 23810;
    hal_refresh_count = 5;
    jim_services_tick(10);
    CHECK_EQ_I(s->width, 320);
    CHECK_EQ_I(s->height, 160);
    CHECK_EQ_I(s->safe_x0, 2);
    CHECK_EQ_I(s->safe_y0, 1);
    CHECK_EQ_I(s->safe_x1, 317);
    CHECK_EQ_I(s->safe_y1, 147);
    CHECK_EQ_I(s->refresh_us, 23810);
    CHECK_EQ_I(s->refreshes, 5);
    CHECK_EQ_I(jim_signal_get(JIM_SIGNAL_SCREEN), (int32_t)(2u | 1u << 8 | 3u << 16 | 13u << 24));
    const uint32_t revision = jim_signals_revision();
    hal_refresh_count = 9; /* the refreshes count all the time: no signal */
    jim_services_tick(20);
    CHECK_EQ_I(s->refreshes, 9);
    CHECK_EQ_I(jim_signals_revision(), revision);
    jim_ui_set_safe((jim_rect){ 0, 0, 316, 147 }); /* the safe area set: pages are drawn again */
    jim_services_tick(30);
    CHECK_EQ_I(s->safe_x1, 316);
    CHECK(jim_signals_revision() != revision);
    jim_ui_set_safe((jim_rect){ -4, -4, 400, 400 }); /* never outside the screen */
    jim_services_tick(40);
    CHECK_EQ_I(s->safe_x0, 0);
    CHECK_EQ_I(s->safe_x1, 320);
    CHECK_EQ_I(s->safe_y1, 160);
    hal_refresh_us = 0; /* a platform with no refresh to lock to */
    jim_services_tick(50);
    CHECK_EQ_I(s->refresh_us, 0);
    jim_ui_set_safe((jim_rect){ 0, 0, 320, 160 });
}

static void screen_set_checked_and_posted(void)
{
    fresh();
    jim_ui_set_screen(320, 160);
    jim_ui_set_safe((jim_rect){ 0, 0, 320, 160 });
    jim_services_tick(10);
    jim_module_config c = { 0 };
    caps = JIM_MODFILE_CAP_SCREEN_SET;
    jim_services_config(&hum, &c);
    CHECK_EQ_I(jim_screen_set_safe_area(c.screen_set, 1, 2, 3, 13), 0);
    CHECK_EQ_I(posts, 1);
    CHECK_EQ_I(posted[0].type, JIM_ACTION_SET_SAFE_AREA);
    CHECK_EQ_I(posted[0].value, JIM_SAFE_AREA_ACTION(1, 2, 3, 13));
    CHECK_EQ_I(jim_screen_set_safe_area(c.screen_set, 256, 0, 0, 0), -1);
    CHECK_EQ_I(jim_screen_set_safe_area(c.screen_set, 100, 0, 61, 0), -1); /* less than half the width left */
    CHECK_EQ_I(jim_screen_set_safe_area(c.screen_set, 0, 41, 0, 40), -1);  /* or the height */
    CHECK_EQ_I(jim_screen_set_safe_area(c.screen_set, 100, 0, 60, 0), 0);
    CHECK_EQ_I(posts, 2);
    /* isolated: through its call's queue, posted after the call only if its file declares the capability */
    posts = 0;
    jim_services_isolated(&hum, &c);
    CHECK_EQ_I(jim_screen_set_safe_area(c.screen_set, 4, 4, 4, 4), 0);
    CHECK_EQ_I(jim_screen_set_safe_area(c.screen_set, 255, 0, 255, 0), 0); /* too little left: the core's to refuse */
    CHECK_EQ_I(jim_screen_set_safe_area(c.screen_set, 300, 0, 0, 0), -1);
    CHECK_EQ_I(posts, 0);
    CHECK_EQ_I(queue_used, 2);
    call_ended(&hum);
    CHECK_EQ_I(posts, 1);
    CHECK_EQ_I(posted[0].value, JIM_SAFE_AREA_ACTION(4, 4, 4, 4));
    /* E276: the half-screen floor is the whole protection now, so it holds for a request written straight into the
     * queue too (the isolated table checks nothing but the range): each side's worst, both sides together, and the
     * most a side may hide */
    posts = 0;
    (void)jim_isolate_request(JIM_ACTION_SET_SAFE_AREA, JIM_SAFE_AREA_ACTION(255, 0, 255, 0));
    (void)jim_isolate_request(JIM_ACTION_SET_SAFE_AREA, JIM_SAFE_AREA_ACTION(161, 0, 0, 0));
    (void)jim_isolate_request(JIM_ACTION_SET_SAFE_AREA, JIM_SAFE_AREA_ACTION(0, 0, 161, 0));
    (void)jim_isolate_request(JIM_ACTION_SET_SAFE_AREA, JIM_SAFE_AREA_ACTION(0, 81, 0, 0));
    (void)jim_isolate_request(JIM_ACTION_SET_SAFE_AREA, JIM_SAFE_AREA_ACTION(0, 0, 0, 81));
    (void)jim_isolate_request(JIM_ACTION_SET_SAFE_AREA, JIM_SAFE_AREA_ACTION(81, 41, 80, 40));
    call_ended(&hum);
    CHECK_EQ_I(posts, 0);
    (void)jim_isolate_request(JIM_ACTION_SET_SAFE_AREA, JIM_SAFE_AREA_ACTION(160, 80, 0, 0)); /* exactly half left */
    call_ended(&hum);
    CHECK_EQ_I(posts, 1);
    posts = 0;
    caps = JIM_MODFILE_CAPS & ~JIM_MODFILE_CAP_SCREEN_SET; /* a forged one: the screen's reading isn't its setting */
    (void)jim_isolate_request(JIM_ACTION_SET_SAFE_AREA, JIM_SAFE_AREA_ACTION(9, 9, 9, 9));
    call_ended(&hum);
    CHECK_EQ_I(posts, 0);
    caps = JIM_MODFILE_CAP_SCREEN;
    jim_module_config none = { 0 };
    jim_services_config(&hum, &none);
    jim_services_isolated(&hum, &none);
    CHECK(none.screen != 0 && none.screen_set == 0);
}

/* ---- the system (E259) ---- */

static void system_only_with_the_capability(void)
{
    fresh();
    jim_module_config c = { 0 };
    caps = JIM_MODFILE_CAPS & ~JIM_MODFILE_CAP_SYSTEM;
    jim_services_config(&hum, &c);
    CHECK(c.system == 0);
    caps = JIM_MODFILE_CAP_SYSTEM;
    module_version = 1u << 16 | 2u << 8 | 3u;
    jim_services_config(&hum, &c);
    CHECK(c.system != 0 && c.transport == 0);
    if (!c.system) {
        return;
    }
    const jim_system_status *s = c.system->state;
    CHECK(s == &jim_service_system);
    CHECK(jim_str_equal(s->os_version, JIM_OS_VERSION));
    const char *v = JIM_OS_VERSION, *v1 = "1.2.3", *v2 = " 0.10.255 x";
    CHECK_EQ_I(s->os_version_number, jim_version_at(&v));
    CHECK_EQ_I(jim_version_at(&v1), 0x010203);
    CHECK_EQ_I(jim_version_at(&v2), 0x000AFF);
    CHECK(v2[0] == ' ' && v2[1] == 'x'); /* left after it */
    CHECK_EQ_I(s->abi, JIM_MODULE_ABI_VERSION);
    CHECK(c.system->id == hum.id); /* its own id and its file's version */
    CHECK_EQ_I(c.system->version, 0x010203);
    CHECK(c.system->installed == 0); /* not a utility */
    CHECK(c.system->capability == 0);
    CHECK_EQ_I(c.system->installed_count, 0);
    /* a utility is told what is installed (the stack): the core's copies, made when it is given the table (E288), with
     * how each runs: privileged or not, what its file declares (which it has: E271, E276), and what of that keeps or
     * changes something on the unit */
    static const jim_module page = { .abi_version = JIM_MODULE_ABI_VERSION, .kind = JIM_MODULE_UTILITY,
                                     .id = "com.example.page", .name = "page" };
    static const jim_module long_name = { .abi_version = JIM_MODULE_ABI_VERSION, .kind = JIM_MODULE_EFFECT,
                                          .id = "com.example.long", .state_size = 1234,
                                          .name = "a name far longer than the table keeps" };
    installed_list[0] = &hum;
    installed_list[1] = &long_name;
    jim_module_config u = { 0 };
    module_privileged = 0;
    const uint32_t page_caps = caps; /* the stub answers with `caps` for any module */
    caps = JIM_MODFILE_CAP_SYSTEM | JIM_MODFILE_CAP_LOG | JIM_MODFILE_CAP_STORAGE | JIM_MODFILE_CAP_SCREEN_SET;
    jim_services_config(&page, &u);
    CHECK(u.system && u.system->installed && u.system->capability);
    CHECK_EQ_I(u.system ? u.system->installed_count : 0u, 2);
    CHECK(u.system && jim_str_equal(u.system->id, "com.example.page"));
    if (u.system && u.system->installed) {
        const jim_system_installed *in = u.system->installed;
        CHECK((const void *)in != (const void *)installed_list); /* copies, not the descriptors */
        CHECK(jim_str_equal(in[0].name, hum.name));
        CHECK_EQ_I(in[0].kind, hum.kind);
        CHECK_EQ_I(in[0].runs, JIM_SYSTEM_ISOLATED);
        CHECK_EQ_I(in[0].declared, caps);
        CHECK_EQ_I(in[0].changes, JIM_MODFILE_CAP_STORAGE | JIM_MODFILE_CAP_SCREEN_SET);
        CHECK_EQ_I(in[1].kind, JIM_MODULE_EFFECT);
        CHECK_EQ_I(in[1].state_size, 1234);
        CHECK_EQ_I(in[1].name[JIM_SYSTEM_NAME_MAX - 1u], 0); /* cut to fit, ended */
        CHECK(jim_str_equal(in[1].name, "a name far longer than "));
        caps = JIM_MODFILE_CAP_SYSTEM | JIM_MODFILE_CAP_TRANSPORT; /* nothing that changes the unit */
        module_privileged = 1;
        jim_services_config(&page, &u); /* given again (its page opened again): copied again */
        CHECK_EQ_I(in[0].runs, JIM_SYSTEM_PRIVILEGED);
        CHECK_EQ_I(in[0].declared, caps);
        CHECK_EQ_I(in[0].changes, 0);
        module_privileged = -1; /* not a module file */
        jim_services_config(&page, &u);
        CHECK_EQ_I(in[0].runs, JIM_SYSTEM_PRIVILEGED); /* linked in, not a file: the core's own code */
        CHECK_EQ_I(in[0].declared, 0);
        CHECK(jim_str_equal(u.system->capability(JIM_MODFILE_CAP_STORAGE), "storage"));
        CHECK(u.system->capability(0x80000000u) == 0);
    }
    module_privileged = 0;
    /* isolated, it reads the same list: the copies are the core's, nothing of another module's (E288) */
    jim_services_isolated(&page, &u);
    CHECK(u.system && u.system->installed != 0 && u.system->capability != 0);
    CHECK_EQ_I(u.system ? u.system->installed_count : 0u, 2);
    caps = page_caps;
    jim_services_forget(&page);
}

static void system_follows_the_memory(void)
{
    fresh();
    const jim_system_status *s = &jim_service_system;
    mem_fast_free = 9000;
    mem_fast_size = 16000;
    mem_big = 1u << 20;
    jim_services_init(0);
    CHECK_EQ_I(s->fast_free, 9000);
    CHECK_EQ_I(s->fast_bytes, 16000);
    CHECK_EQ_I(s->big_free, 1u << 20);
    const uint32_t revision = jim_signals_revision();
    mem_fast_free = 7000; /* a module was put: asked once a second */
    jim_services_tick(500);
    CHECK_EQ_I(s->fast_free, 9000);
    jim_services_tick(1000);
    CHECK_EQ_I(s->fast_free, 7000);
    CHECK_EQ_I(jim_signals_revision(), revision); /* not a signal: no page is drawn again for it */
}

/* ---- storage (E270): a module's own folder ---- */

static jim_storage_entry scratch_entry[1];

static void storage_only_declared_and_with_a_storage(void)
{
    fresh();
    jim_module_config c = { 0 };
    caps = JIM_MODFILE_CAPS & ~JIM_MODFILE_CAP_STORAGE; /* everything but storage declared */
    jim_services_config(&hum, &c);
    CHECK(c.storage == 0);
    CHECK_EQ_I(jim_storage_write(c.storage, "a", "x", 1), JIM_STORAGE_REFUSED); /* the null table: refused, no crash */
    caps = JIM_MODFILE_CAP_STORAGE;
    hal_storage = 0;
    jim_services_config(&hum, &c);
    CHECK(c.storage == 0); /* a platform with no storage */
    hal_storage = 1;
    jim_services_config(&bad_id, &c);
    CHECK(c.storage == 0); /* an id that can't name a folder */
    jim_services_config(&hum, &c);
    CHECK(c.storage != 0);
    CHECK_EQ_I(c.storage->state->free_bytes, 0); /* until its first list, write or remove */
    CHECK_EQ_I(c.storage->state->done, 0);
    CHECK_EQ_I(folder.calls, 0);
}

static void storage_privileged_waits_for_the_main_loop(void)
{
    fresh();
    jim_module_config c = { 0 };
    caps = JIM_MODFILE_CAP_STORAGE;
    jim_services_config(&hum, &c);
    const jim_storage_service *st = c.storage;
    char buffer[8];
    folder.answer = 4;
    /* asked in its callback: nothing done there (the callback's stack is small), carried out by the main loop after */
    CHECK_EQ_I(jim_storage_read(st, "tune", 2, buffer, sizeof buffer), JIM_ASKED);
    CHECK_EQ_I(folder.calls, 0);
    CHECK_EQ_I(st->state->done, 0);
    jim_services_asked();
    CHECK_EQ_I(folder.op, 'r');
    CHECK(jim_str_equal(folder.id, "com.example.hum")); /* its own folder: the id is the core's, not the caller's */
    CHECK(jim_str_equal(folder.name, "tune"));
    CHECK(folder.p == buffer);
    CHECK_EQ_I(folder.a, 2);
    CHECK_EQ_I(folder.b, 8);
    CHECK_EQ_I(st->state->done, 1);
    CHECK_EQ_I(st->state->result, 4);
    jim_services_asked(); /* once */
    CHECK_EQ_I(folder.calls, 1);
    /* two a pass; a third is told to ask again */
    folder.answer = 0;
    jim_storage_entry e;
    CHECK_EQ_I(jim_storage_write(st, "tune", "abc", 3), JIM_ASKED);
    CHECK_EQ_I(jim_storage_list(st, 1, &e), JIM_ASKED);
    CHECK_EQ_I(jim_storage_remove(st, "gone"), JIM_STORAGE_NOT_NOW);
    jim_services_asked();
    CHECK_EQ_I(folder.calls, 3);
    CHECK_EQ_I(folder.op, 'l'); /* in the order asked */
    CHECK_EQ_I(folder.a, 1);
    CHECK_EQ_I(st->state->used, 77); /* the folder's state follows */
    CHECK_EQ_I(st->state->done, 3);
    folder.answer = JIM_STORAGE_NO_FILE;
    CHECK_EQ_I(jim_storage_remove(st, "gone"), JIM_ASKED);
    jim_services_asked();
    CHECK_EQ_I(folder.op, 'x');
    CHECK_EQ_I(st->state->done, 4);
    CHECK_EQ_I(st->state->result, JIM_STORAGE_NO_FILE);
    /* a name too long stays too long (the store refuses it), whatever follows its 25th character */
    CHECK_EQ_I(jim_storage_remove(st, "0123456789012345678901234/../../system/privileged"), JIM_ASKED);
    jim_services_asked();
    CHECK_EQ_I(folder.op, 'x');
    CHECK(jim_str_equal(folder.name, "0123456789012345678901234"));
    /* never on the audio path */
    const unsigned calls = folder.calls;
    in_audio_path = 1;
    CHECK_EQ_I(jim_storage_write(st, "tune", "abc", 3), JIM_STORAGE_NOT_NOW);
    CHECK_EQ_I(jim_storage_read(st, "tune", 0, buffer, 8), JIM_STORAGE_NOT_NOW);
    in_audio_path = 0;
    jim_services_asked();
    CHECK_EQ_I(folder.calls, calls);
    /* a table that isn't one the core gave: refused */
    const jim_storage_service forged = *st;
    CHECK_EQ_I(forged.put(&forged, "tune", "abc", 3), JIM_STORAGE_REFUSED);
    /* unloaded with a request waiting: dropped; and its table is nobody's */
    CHECK_EQ_I(jim_storage_write(st, "tune", "abc", 3), JIM_ASKED);
    jim_services_forget(&hum);
    jim_services_asked();
    CHECK_EQ_I(folder.calls, calls);
    CHECK_EQ_I(jim_storage_write(st, "tune", "abc", 3), JIM_STORAGE_REFUSED);
    jim_services_asked();
    CHECK_EQ_I(folder.calls, calls);
}

/* E276 (the owner, 2026-12-09): nothing rations a module's writes and removes; each asked is carried out. */
static void storage_writes_are_not_rationed(void)
{
    fresh();
    jim_services_init(0);
    jim_module_config c = { 0 };
    caps = JIM_MODFILE_CAP_STORAGE;
    jim_services_config(&hum, &c);
    const jim_storage_service *st = c.storage;
    folder.answer = 0;
    for (unsigned i = 0; i < 100u; i++) { /* 16 at once was the ration */
        CHECK_EQ_I(i & 1u ? jim_storage_remove(st, "tune") : jim_storage_write(st, "tune", "abc", 3), JIM_ASKED);
        jim_services_asked();
        CHECK_EQ_I(st->state->result, 0);
    }
    CHECK_EQ_I(folder.calls, 100);
    CHECK_EQ_I(st->state->done, 100);
    /* what stays is one callback's: two requests, a third refused (the main loop's work stays bounded) */
    CHECK_EQ_I(jim_storage_write(st, "a", "abc", 3), JIM_ASKED);
    CHECK_EQ_I(jim_storage_write(st, "b", "abc", 3), JIM_ASKED);
    CHECK_EQ_I(jim_storage_write(st, "c", "abc", 3), JIM_STORAGE_NOT_NOW);
    jim_services_asked();
    CHECK_EQ_I(folder.calls, 102);
    CHECK_EQ_I(jim_storage_list(st, 0, scratch_entry), JIM_ASKED);
    jim_services_asked();
    CHECK_EQ_I(folder.calls, 103);
    jim_services_forget(&hum);
}

static void storage_isolated_is_asked_and_carried_after_the_call(void)
{
    fresh();
    jim_module_config c = { 0 };
    caps = JIM_MODFILE_CAP_STORAGE;
    jim_services_config(&hum, &c);
    jim_services_isolated(&hum, &c);
    const jim_storage_service *st = c.storage;
    CHECK(st != 0);
    /* no call in progress, or the audio path's: refused, nothing queued */
    CHECK_EQ_I(jim_storage_write(st, "tune", own_memory, 3), JIM_STORAGE_NOT_NOW);
    /* a main-loop call: asked, nothing done until it returns */
    asks_open = 1;
    CHECK_EQ_I(jim_storage_write(st, "tune", own_memory + 8, 300), JIM_ASKED);
    CHECK_EQ_I(jim_storage_read(st, "tune", 4, own_memory + 512, 100000), JIM_ASKED);
    CHECK_EQ_I(jim_storage_remove(st, "third"), JIM_STORAGE_NOT_NOW); /* two a call */
    CHECK_EQ_I(folder.calls, 0);
    CHECK_EQ_I(st->state->done, 0);
    folder.answer = 9;
    asks_carried(&hum);
    CHECK_EQ_I(folder.calls, 2);
    CHECK_EQ_I(st->state->done, 2);
    CHECK_EQ_I(st->state->result, 9);
    CHECK_EQ_I(folder.op, 'r'); /* the last one: the read, its size bounded */
    CHECK(jim_str_equal(folder.id, "com.example.hum"));
    CHECK(folder.p == own_memory + 512);
    CHECK_EQ_I(folder.a, 4);
    CHECK_EQ_I(folder.b, JIM_STORAGE_READ_MAX);
    /* the others */
    asks_open = 1;
    CHECK_EQ_I(jim_storage_list(st, 3, (jim_storage_entry *)(void *)own_memory), JIM_ASKED);
    CHECK_EQ_I(jim_storage_remove(st, "tune"), JIM_ASKED);
    asks_carried(&hum);
    CHECK_EQ_I(folder.calls, 4);
    CHECK_EQ_I(folder.op, 'x');
    CHECK(jim_str_equal(folder.name, "tune"));
    /* refused before it is queued */
    asks_open = 1;
    CHECK_EQ_I(jim_storage_write(st, 0, own_memory, 1), JIM_STORAGE_BAD_NAME);
    CHECK_EQ_I(asks_used, 0);
    asks_open = 0;
}


/* Issue #78: a file written as it grows: one module's at a time; its pieces and header from its own memory; dropped
 * when its module is unloaded. */
static void storage_grows_one_at_a_time(void)
{
    fresh();
    jim_module_config c = { 0 }, d = { 0 };
    caps = JIM_MODFILE_CAP_STORAGE;
    jim_services_config(&hum, &c);
    jim_services_config(&drone, &d);
    const jim_storage_service *st = c.storage, *other = d.storage;
    static const uint8_t head[44] = { 'R' };
    static const uint8_t piece[100] = { 1 };
    folder.answer = 0;
    CHECK_EQ_I(jim_storage_open(st, "track1.wav", 44), JIM_ASKED);
    jim_services_asked();
    CHECK_EQ_I(folder.op, 'o');
    CHECK(jim_str_equal(folder.id, "com.example.hum"));
    CHECK(jim_str_equal(folder.name, "track1.wav"));
    CHECK_EQ_I(folder.a, 44);
    CHECK_EQ_I(st->state->result, 0);
    /* another module: told to wait, the folder not asked */
    const unsigned calls = folder.calls;
    CHECK_EQ_I(jim_storage_open(other, "x.wav", 44), JIM_ASKED);
    CHECK_EQ_I(jim_storage_append(other, piece, 10), JIM_ASKED);
    jim_services_asked();
    CHECK_EQ_I(folder.calls, calls);
    CHECK_EQ_I(other->state->result, JIM_STORAGE_REFUSED); /* the append: it has none open */
    CHECK_EQ_I(other->state->done, 2);
    CHECK_EQ_I(jim_storage_open(other, "x.wav", 44), JIM_ASKED);
    jim_services_asked();
    CHECK_EQ_I(other->state->result, JIM_STORAGE_BUSY);
    /* the one that has it: its pieces, then its header till it says done */
    CHECK_EQ_I(jim_storage_append(st, piece, sizeof piece), JIM_ASKED);
    jim_services_asked();
    CHECK_EQ_I(folder.op, 'a');
    CHECK(folder.p == piece);
    CHECK_EQ_I(folder.b, 100);
    CHECK_EQ_I(st->state->result, 100);
    folder.answer = 1;
    CHECK_EQ_I(jim_storage_close(st, head), JIM_ASKED);
    jim_services_asked();
    CHECK_EQ_I(folder.op, 'c');
    CHECK(folder.p == head);
    CHECK_EQ_I(st->state->result, 1);
    CHECK_EQ_I(jim_storage_open(other, "x.wav", 44), JIM_ASKED); /* not yet whole: still its */
    jim_services_asked();
    CHECK_EQ_I(other->state->result, JIM_STORAGE_BUSY);
    folder.answer = 0;
    CHECK_EQ_I(jim_storage_close(st, head), JIM_ASKED);
    jim_services_asked();
    CHECK_EQ_I(st->state->result, 0);
    /* whole: the other may have one now; unloaded with it open, it is dropped */
    CHECK_EQ_I(jim_storage_open(other, "x.wav", 44), JIM_ASKED);
    jim_services_asked();
    CHECK_EQ_I(other->state->result, 0);
    CHECK_EQ_I(grow_drops, 0);
    jim_services_forget(&drone);
    CHECK_EQ_I(grow_drops, 1);
    CHECK_EQ_I(jim_storage_open(st, "track2.wav", 44), JIM_ASKED);
    jim_services_asked();
    CHECK_EQ_I(st->state->result, 0);
    jim_services_forget(&hum);
    CHECK_EQ_I(grow_drops, 2);
}

/* Isolated: the pieces and the header must be its own memory, the header as long as it said at open. */
static void storage_grows_isolated(void)
{
    fresh();
    jim_module_config c = { 0 };
    caps = JIM_MODFILE_CAP_STORAGE;
    jim_services_config(&hum, &c);
    jim_services_isolated(&hum, &c);
    const jim_storage_service *st = c.storage;
    const jim_storage_status *state = st->state;
    folder.answer = 0;
    asks_open = 1;
    CHECK_EQ_I(jim_storage_open(st, "track1.wav", 44), JIM_ASKED);
    CHECK_EQ_I(jim_storage_append(st, own_memory, 9000), JIM_ASKED);
    asks_carried(&hum);
    CHECK_EQ_I(state->done, 2);
    CHECK_EQ_I(folder.op, 'a');
    CHECK_EQ_I(folder.b, JIM_STORAGE_READ_MAX); /* bounded */
    /* not its memory: refused, nothing read */
    const unsigned calls = folder.calls;
    asks[0] = (jim_ask){ JIM_ASK_STORAGE_APPEND, "", core_memory, 0, 16 };
    asks[1] = (jim_ask){ JIM_ASK_STORAGE_CLOSE, "", own_memory + sizeof own_memory - 20u, 0, 0 }; /* 44 past its end */
    asks_used = 2;
    asks_carried(&hum);
    CHECK_EQ_I(folder.calls, calls);
    CHECK_EQ_I(state->result, JIM_STORAGE_REFUSED);
    /* its header, then dropped by a null one */
    asks_open = 1;
    CHECK_EQ_I(jim_storage_close(st, own_memory), JIM_ASKED);
    asks_carried(&hum);
    CHECK_EQ_I(folder.op, 'c');
    CHECK(folder.p == own_memory);
    CHECK_EQ_I(state->result, 0);
    asks_open = 1;
    CHECK_EQ_I(jim_storage_open(st, "track2.wav", 44), JIM_ASKED);
    CHECK_EQ_I(jim_storage_close(st, 0), JIM_ASKED);
    asks_carried(&hum);
    CHECK_EQ_I(folder.op, 'c');
    CHECK(folder.p == 0);
    jim_services_forget(&hum);
}

/* What a module might leave in its queue by hand, whatever its table would have: each checked after the call. */
static void storage_forged_asks_are_refused(void)
{
    fresh();
    jim_module_config c = { 0 };
    caps = JIM_MODFILE_CAP_STORAGE;
    jim_services_config(&hum, &c);
    jim_services_isolated(&hum, &c);
    const jim_storage_status *state = c.storage->state;
    /* memory that isn't the module's: nothing read from it into a file, nothing written there from one */
    asks_open = 1;
    asks[0] = (jim_ask){ JIM_ASK_STORAGE_WRITE, "leak", core_memory, 0, 16 };
    asks[1] = (jim_ask){ JIM_ASK_STORAGE_READ, "tune", core_memory, 0, 16 };
    asks_used = 2;
    asks_carried(&hum);
    CHECK_EQ_I(folder.calls, 0);
    CHECK_EQ_I(state->result, JIM_STORAGE_REFUSED);
    CHECK_EQ_I(state->done, 2);
    /* its own memory, but running past its end; a list's entry outside it; a null */
    asks[0] = (jim_ask){ JIM_ASK_STORAGE_READ, "tune", own_memory + sizeof own_memory - 8u, 0, 64 };
    asks[1] = (jim_ask){ JIM_ASK_STORAGE_LIST, "", core_memory, 0, 0 };
    asks_used = 2;
    asks_carried(&hum);
    asks[0] = (jim_ask){ JIM_ASK_STORAGE_WRITE, "tune", 0, 0, 4 };
    asks_used = 1;
    asks_carried(&hum);
    CHECK_EQ_I(folder.calls, 0);
    /* E276: a write has no size limit but its memory's: one byte more than the module has, and a huge size that
     * would wrap an address, are not its own memory */
    asks[0] = (jim_ask){ JIM_ASK_STORAGE_WRITE, "tune", own_memory, 0, (uint32_t)sizeof own_memory + 1u };
    asks[1] = (jim_ask){ JIM_ASK_STORAGE_WRITE, "tune", own_memory + 8, 0, 0xFFFFFFF0u };
    asks_used = 2;
    asks_carried(&hum);
    CHECK_EQ_I(folder.calls, 0);
    CHECK_EQ_I(state->result, JIM_STORAGE_REFUSED);
    /* a read asking for the whole address space: bounded, then checked against its memory */
    asks[0] = (jim_ask){ JIM_ASK_STORAGE_READ, "tune", own_memory, 0, 0xFFFFFFFFu };
    asks_used = 1;
    asks_carried(&hum);
    CHECK_EQ_I(folder.calls, 1);
    CHECK_EQ_I(folder.b, JIM_STORAGE_READ_MAX);
    /* and all of its memory in one write: carried out whole */
    asks[0] = (jim_ask){ JIM_ASK_STORAGE_WRITE, "all", own_memory, 0, (uint32_t)sizeof own_memory };
    asks_used = 1;
    asks_carried(&hum);
    CHECK_EQ_I(folder.calls, 2);
    CHECK_EQ_I(folder.b, sizeof own_memory);
    folder.calls = 1;
    /* a request that is none of them */
    asks[0] = (jim_ask){ 99, "tune", own_memory, 0, 4 };
    asks[1] = (jim_ask){ 0, "tune", own_memory, 0, 4 };
    asks_used = 2;
    const uint32_t done = state->done;
    asks_carried(&hum);
    CHECK_EQ_I(folder.calls, 1);
    CHECK_EQ_I(state->done, done);
    /* an empty file: no memory read at all, so none to check */
    asks[0] = (jim_ask){ JIM_ASK_STORAGE_WRITE, "empty", 0, 0, 0 };
    asks_used = 1;
    asks_carried(&hum);
    CHECK_EQ_I(folder.calls, 2);
    CHECK_EQ_I(folder.b, 0);
    /* declared, but on a platform with no storage its table was null: whatever it queued is refused */
    hal_storage = 0;
    asks[0] = (jim_ask){ JIM_ASK_STORAGE_WRITE, "tune", own_memory, 0, 4 };
    asks[1] = (jim_ask){ JIM_ASK_STORAGE_READ, "tune", own_memory, 0, 4 };
    asks_used = 2;
    asks_carried(&hum);
    CHECK_EQ_I(folder.calls, 2);
    CHECK_EQ_I(state->result, JIM_STORAGE_REFUSED);
    hal_storage = 1;
    /* a module that didn't declare storage (its table was null): whatever it queued is refused */
    caps = JIM_MODFILE_CAP_TRANSPORT;
    asks[0] = (jim_ask){ JIM_ASK_STORAGE_WRITE, "tune", own_memory, 0, 4 };
    asks[1] = (jim_ask){ JIM_ASK_STORAGE_REMOVE, "tune", 0, 0, 0 };
    asks_used = 2;
    asks_carried(&hum);
    CHECK_EQ_I(folder.calls, 2);
    /* and a module the services never gave a table to at all */
    static const jim_module stranger = { .abi_version = JIM_MODULE_ABI_VERSION, .kind = JIM_MODULE_EFFECT,
                                         .id = "com.example.stranger", .name = "stranger" };
    caps = JIM_MODFILE_CAP_STORAGE;
    asks[0] = (jim_ask){ JIM_ASK_STORAGE_WRITE, "tune", own_memory, 0, 4 };
    asks_used = 1;
    asks_carried(&stranger);
    CHECK_EQ_I(folder.calls, 2);
    /* and one that declared storage under an id that names no folder (no table for it either) */
    caps = JIM_MODFILE_CAP_STORAGE | JIM_MODFILE_CAP_TRANSPORT;
    jim_module_config b = { 0 };
    jim_services_config(&bad_id, &b); /* it has a set of tables (the transport's), and no storage */
    CHECK(b.storage == 0 && b.transport != 0);
    asks[0] = (jim_ask){ JIM_ASK_STORAGE_WRITE, "tune", own_memory, 0, 4 };
    asks_used = 1;
    asks_carried(&bad_id);
    CHECK_EQ_I(folder.calls, 2);
    jim_services_forget(&bad_id);
}

/* ---- the sample library and the motion, by capability (E272) ---- */

static void samples_and_motion_only_with_their_capabilities(void)
{
    fresh();
    jim_module_config c = { 0 };
    caps = JIM_MODFILE_CAPS & ~(JIM_MODFILE_CAP_SAMPLES | JIM_MODFILE_CAP_MOTION);
    jim_services_config(&hum, &c);
    CHECK(c.samples == 0);
    CHECK(c.motion == 0);
    CHECK(!jim_services_motion(&hum));
    caps = JIM_MODFILE_CAP_SAMPLES | JIM_MODFILE_CAP_MOTION;
    jim_services_config(&hum, &c);
    CHECK(c.samples == &jim_samples_library); /* a privileged module's: the library itself, answered at once */
    CHECK(c.samples->state == 0);
    CHECK(c.motion == &the_motion);
    CHECK(jim_services_motion(&hum)); /* the platform is asked while it is placed (audio.c) */
    jim_services_config(&hum, &c);
    jim_services_forget(&hum);
    CHECK(!jim_services_motion(&hum));
}

static void samples_isolated_are_asked_and_bounded(void)
{
    fresh();
    jim_module_config c = { 0 };
    caps = JIM_MODFILE_CAP_SAMPLES;
    jim_services_config(&hum, &c);
    jim_services_isolated(&hum, &c);
    const jim_samples *lib = c.samples;
    CHECK(lib != 0 && lib != &jim_samples_library);
    CHECK(lib->state != 0);
    CHECK_EQ_I(lib->indexing(), 1); /* the core's own flag: read at once */
    CHECK_EQ_I(lib->count("samples"), -1); /* no main-loop call in progress (the audio path): refused */
    CHECK_EQ_I(lib->read("samples/kick.wav", 0, own_memory, 64), -2);
    asks_open = 1;
    CHECK_EQ_I(lib->count("samples"), JIM_ASKED);
    CHECK_EQ_I(lib->entry("samples", 2, (jim_sample_entry *)(void *)own_memory), JIM_ASKED);
    CHECK_EQ_I(library.calls, 0);
    asks_carried(&hum);
    CHECK_EQ_I(library.calls, 2);
    CHECK_EQ_I(library.op, 'e');
    CHECK_EQ_I(library.a, 2);
    CHECK_EQ_I(lib->state->done, 2);
    CHECK_EQ_I(lib->state->result, 0);
    asks_open = 1;
    CHECK_EQ_I(lib->read("samples/kick.wav", 100, own_memory, 1u << 20), JIM_ASKED);
    asks_carried(&hum);
    CHECK_EQ_I(library.op, 'r');
    CHECK(jim_str_equal(library.text, "samples/kick.wav"));
    CHECK_EQ_I(library.a, 100);
    CHECK_EQ_I(library.b, JIM_SAMPLES_READ_MAX); /* a piece: bounded */
    CHECK_EQ_I(lib->state->result, (int32_t)JIM_SAMPLES_READ_MAX);
    /* forged: into memory that isn't its own; without the capability */
    const unsigned calls = library.calls;
    asks[0] = (jim_ask){ JIM_ASK_SAMPLES_READ, "samples/kick.wav", core_memory, 0, 16 };
    asks[1] = (jim_ask){ JIM_ASK_SAMPLES_ENTRY, "samples", core_memory, 0, 0 };
    asks_used = 2;
    asks_carried(&hum);
    CHECK_EQ_I(library.calls, calls);
    CHECK_EQ_I(lib->state->result, -1);
    caps = JIM_MODFILE_CAP_TRANSPORT;
    asks[0] = (jim_ask){ JIM_ASK_SAMPLES_COUNT, "samples", 0, 0, 0 };
    asks_used = 1;
    asks_carried(&hum);
    CHECK_EQ_I(library.calls, calls);
}

/* ---- E292: the expression's shapes (the envelope's curve, the tuning) ---- */

static struct {
    unsigned curves, tunings;
    jim_curve curve;
    jim_tuning tuning;
} staged;
int jim_audio_play_curve(const jim_curve *curve)
{
    staged.curve = *curve;
    staged.curves++;
    return 0;
}
int jim_audio_play_tuning(const jim_tuning *tuning)
{
    staged.tuning = *tuning;
    staged.tunings++;
    return 0;
}

static const jim_module voice_page = { .abi_version = JIM_MODULE_ABI_VERSION, .kind = JIM_MODULE_SYNTH_EXPRESSION,
                                       .id = "com.example.shape", .name = "shape" };
static const jim_module drum_page = { .abi_version = JIM_MODULE_ABI_VERSION, .kind = JIM_MODULE_DRUM_EXPRESSION,
                                      .id = "com.example.hits", .name = "hits" };

/* A shape is checked where it is asked (lengths, levels, rates), taken only from the main loop, only for the synth
 * channel; the core stages what passed. */
static void expression_shapes_are_checked(void)
{
    fresh();
    staged.curves = staged.tunings = 0;
    jim_module_config c = { 0 }, d = { 0 };
    caps = JIM_MODFILE_CAP_EXPRESSION;
    jim_services_config(&voice_page, &c);
    jim_services_config(&drum_page, &d);
    CHECK(c.expression != 0 && d.expression != 0);
    jim_curve curve;
    jim_curve_classic(&curve, 1000, 2000, 3000, 4000);
    CHECK_EQ_I(jim_expression_set_curve(c.expression, &curve), 0);
    CHECK_EQ_I(staged.curves, 1);
    CHECK(jim_curve_same(&staged.curve, &curve));
    CHECK_EQ_I(jim_expression_set_curve(d.expression, &curve), -1); /* the drum channel has no curve */
    CHECK_EQ_I(jim_expression_set_curve(c.expression, 0), -1);
    jim_curve bad = curve;
    bad.segment[0].target = -1; /* a level out of range */
    CHECK_EQ_I(jim_expression_set_curve(c.expression, &bad), -1);
    bad = curve;
    bad.held = 8; /* more segments than there are */
    CHECK_EQ_I(jim_expression_set_curve(c.expression, &bad), -1);
    bad = curve;
    bad.segment[2].rate = Q31_MAX; /* a fall that never ends */
    CHECK_EQ_I(jim_expression_set_curve(c.expression, &bad), -1);
    in_audio_path = 1;
    CHECK_EQ_I(jim_expression_set_curve(c.expression, &curve), -1); /* not from the audio path */
    in_audio_path = 0;
    CHECK_EQ_I(staged.curves, 1);
    jim_tuning tuning = { { 0, -100, 39, 0, -137 }, -318, 0 };
    CHECK_EQ_I(jim_expression_set_tuning(c.expression, &tuning), 0);
    CHECK_EQ_I(staged.tunings, 1);
    CHECK_EQ_I(staged.tuning.reference, -318);
    CHECK_EQ_I(jim_expression_set_tuning(d.expression, &tuning), -1);
    tuning.offset[11] = 12001;
    CHECK_EQ_I(jim_expression_set_tuning(c.expression, &tuning), -1);
    tuning.offset[11] = 0;
    tuning.zero = 1;
    CHECK_EQ_I(jim_expression_set_tuning(c.expression, &tuning), -1);
    CHECK_EQ_I(staged.tunings, 1);
    /* without the capability there is no table to ask */
    caps = 0;
    jim_module_config none = { 0 };
    jim_services_config(&voice_page, &none);
    CHECK(none.expression == 0);
    CHECK_EQ_I(jim_expression_set_curve(none.expression, &curve), -1);
}

/* An isolated module's shape: asked through its call's queue (so from idle() and background() only), read from its
 * own memory after the call and checked again there; a forged ask reads nothing. */
static void expression_shapes_isolated(void)
{
    fresh();
    staged.curves = staged.tunings = 0;
    jim_module_config c = { 0 };
    caps = JIM_MODFILE_CAP_EXPRESSION;
    jim_services_config(&voice_page, &c);
    jim_services_isolated(&voice_page, &c);
    jim_curve *mine = (jim_curve *)(void *)own_memory;
    jim_tuning *tune = (jim_tuning *)(void *)(own_memory + 256);
    jim_curve_classic(mine, 100, 200, 300, 400);
    *tune = (jim_tuning){ { 5, -5 }, 79, 0 };
    CHECK_EQ_I(jim_expression_set_curve(c.expression, mine), -1); /* no main-loop call in progress */
    asks_open = 1;
    CHECK_EQ_I(jim_expression_set_curve(c.expression, mine), 0);
    CHECK_EQ_I(jim_expression_set_tuning(c.expression, tune), 0);
    CHECK_EQ_I(staged.curves, 0); /* only asked: carried out after the call */
    asks_carried(&voice_page);
    CHECK_EQ_I(staged.curves, 1);
    CHECK_EQ_I(staged.tunings, 1);
    CHECK(jim_curve_same(&staged.curve, mine));
    CHECK_EQ_I(staged.tuning.offset[1], -5);
    asks_open = 1;
    mine->segment[1].kind = 9;
    CHECK_EQ_I(jim_expression_set_curve(c.expression, mine), -1); /* checked before it is queued: the answer says so */
    asks_carried(&voice_page);
    CHECK_EQ_I(staged.curves, 1);
    /* forged: a queue written by hand */
    static jim_curve cores; /* a valid curve, but not in the module's memory */
    jim_curve_classic(&cores, 100, 200, 300, 400);
    jim_curve_classic(mine, 100, 200, 300, 400);
    asks[0] = (jim_ask){ JIM_ASK_PLAY_CURVE, "", &cores, 0, 0 };
    asks_used = 1;
    asks_carried(&voice_page);
    CHECK_EQ_I(staged.curves, 1);
    mine->released = 0; /* its own memory, but not a curve */
    asks[0] = (jim_ask){ JIM_ASK_PLAY_CURVE, "", mine, 0, 0 };
    asks_used = 1;
    asks_carried(&voice_page);
    CHECK_EQ_I(staged.curves, 1);
    jim_curve_classic(mine, 100, 200, 300, 400);
    asks[0] = (jim_ask){ JIM_ASK_PLAY_CURVE, "", mine, 0, 0 };
    asks_used = 1;
    asks_carried(&drum_page); /* a drum's page: no curve to set */
    CHECK_EQ_I(staged.curves, 1);
    caps = JIM_MODFILE_CAP_TRANSPORT; /* not declared */
    asks[0] = (jim_ask){ JIM_ASK_PLAY_CURVE, "", mine, 0, 0 };
    asks[1] = (jim_ask){ JIM_ASK_PLAY_TUNING, "", tune, 0, 0 };
    asks_used = 2;
    asks_carried(&voice_page);
    CHECK_EQ_I(staged.curves, 1);
    CHECK_EQ_I(staged.tunings, 1);
    /* and the shapes' actions aren't a module's to post */
    caps = JIM_MODFILE_CAP_EXPRESSION;
    CHECK_EQ_I(jim_services_request(&voice_page, &(jim_action){ JIM_ACTION_HOST_PLAY_CURVE, 0, 0, 0 }), -1);
    CHECK_EQ_I(jim_services_request(&voice_page, &(jim_action){ JIM_ACTION_HOST_PLAY_TUNING, 0, 0, 0 }), -1);
    CHECK_EQ_I(jim_services_request(&voice_page, &(jim_action){ JIM_ACTION_HOST_EXPRESSION_ALL, 0, 0, 0 }), -1);
}

/* E302: the song is the multitrack's alone, and only where there is storage: every other module that declares the
 * tracks reads them and has nothing to ask. Its requests go to the song's queue, never from the audio path; isolated,
 * through its call's queue of asks, where only a multitrack's are carried out. */
static void the_song_is_the_multitracks(void)
{
    static const jim_module tape = { .abi_version = JIM_MODULE_ABI_VERSION, .kind = JIM_MODULE_MULTITRACK,
                                     .id = "com.example.tape", .name = "tape" };
    fresh();
    caps = JIM_MODFILE_CAP_TRACKS;
    hal_storage = 1;
    jim_module_config reader = { 0 }, c = { 0 };
    jim_services_config(&hum, &reader);
    CHECK(reader.tracks && reader.tracks->state == &jim_service_tracks);
    CHECK(reader.tracks->song == 0 && reader.tracks->fetch == 0 && reader.tracks->keep == 0 &&
          reader.tracks->commit == 0 && reader.tracks->table == 0);
    jim_services_config(&tape, &c);
    CHECK(c.tracks && c.tracks->song == &jim_service_song);
    song_asked.calls = 0;
    CHECK_EQ_I(c.tracks->fetch(c.tracks, 7, 4096, 1000, 1), 0);
    CHECK(song_asked.calls == 1 && song_asked.op == JIM_SONG_FETCH && song_asked.chunk == 7 &&
          song_asked.at == 4096 && song_asked.bytes == 1000 && song_asked.extra == 1);
    CHECK_EQ_I(c.tracks->keep(c.tracks, 8, 16, 2000), 0);
    CHECK(song_asked.calls == 2 && song_asked.op == JIM_SONG_KEEP && song_asked.chunk == 8 && song_asked.at == 16 &&
          song_asked.bytes == 2000);
    CHECK_EQ_I(c.tracks->commit(c.tracks, 32, 300, 8192), 0);
    CHECK(song_asked.calls == 3 && song_asked.op == JIM_SONG_COMMIT && song_asked.at == 32 &&
          song_asked.bytes == 300 && song_asked.extra == 8192);
    CHECK_EQ_I(c.tracks->table(c.tracks, 64, 500), 0);
    CHECK(song_asked.calls == 4 && song_asked.op == JIM_SONG_TABLE && song_asked.at == 64 && song_asked.bytes == 500);
    in_audio_path = 1;
    CHECK_EQ_I(c.tracks->fetch(c.tracks, 7, 4096, 1000, 0), -1);
    CHECK_EQ_I(c.tracks->keep(c.tracks, 8, 16, 2000), -1);
    CHECK_EQ_I(c.tracks->commit(c.tracks, 32, 300, 8192), -1);
    CHECK_EQ_I(c.tracks->table(c.tracks, 64, 500), -1);
    in_audio_path = 0;
    CHECK_EQ_I(song_asked.calls, 4);
    /* isolated: asked, carried out after the call */
    jim_services_isolated(&tape, &c);
    CHECK(c.tracks->state == &jim_service_tracks_lent && c.tracks->song == &jim_service_song);
    CHECK_EQ_I(c.tracks->fetch(c.tracks, 7, 4096, 1000, 1), -1); /* no main-loop call in progress */
    asks_open = 1;
    CHECK_EQ_I(c.tracks->fetch(c.tracks, 9, 4096, 1000, 1), 0);
    CHECK_EQ_I(c.tracks->keep(c.tracks, 10, 16, 2000), 0);
    CHECK_EQ_I(song_asked.calls, 4);
    asks_carried(&tape);
    CHECK(song_asked.calls == 6 && song_asked.op == JIM_SONG_KEEP && song_asked.chunk == 10 && song_asked.at == 16 &&
          song_asked.bytes == 2000);
    asks_open = 1;
    CHECK_EQ_I(c.tracks->fetch(c.tracks, 9, 4096, 1000, 1), 0);
    asks_carried(&tape);
    CHECK(song_asked.calls == 7 && song_asked.op == JIM_SONG_FETCH && song_asked.chunk == 9 &&
          song_asked.at == 4096 && song_asked.bytes == 1000 && song_asked.extra == 1);
    asks_open = 1;
    CHECK_EQ_I(c.tracks->commit(c.tracks, 32, 300, 8192), 0);
    CHECK_EQ_I(c.tracks->table(c.tracks, 64, 500), 0);
    asks_carried(&tape);
    CHECK(song_asked.calls == 9 && song_asked.op == JIM_SONG_TABLE && song_asked.at == 64 && song_asked.bytes == 500);
    /* forged: another kind of module's queue, or one that doesn't declare the tracks */
    asks[0] = (jim_ask){ JIM_ASK_SONG_KEEP, "", (void *)(uintptr_t)16, 3, 100 };
    asks_used = 1;
    asks_carried(&hum);
    CHECK_EQ_I(song_asked.calls, 9);
    caps = JIM_MODFILE_CAP_STORAGE;
    asks[0] = (jim_ask){ JIM_ASK_SONG_KEEP, "", (void *)(uintptr_t)16, 3, 100 };
    asks_used = 1;
    asks_carried(&tape);
    CHECK_EQ_I(song_asked.calls, 9);
    /* no storage here: the multitrack has its tracks and no song */
    caps = JIM_MODFILE_CAP_TRACKS;
    hal_storage = 0;
    jim_module_config bare = { 0 };
    jim_services_config(&tape, &bare);
    CHECK(bare.tracks && bare.tracks->song == 0 && bare.tracks->fetch == 0);
    jim_services_isolated(&tape, &bare);
    CHECK(bare.tracks->state == &jim_service_tracks_lent && bare.tracks->song == 0 && bare.tracks->fetch == 0);
    asks[0] = (jim_ask){ JIM_ASK_SONG_KEEP, "", (void *)(uintptr_t)16, 3, 100 };
    asks_used = 1;
    asks_carried(&tape);
    CHECK_EQ_I(song_asked.calls, 9);
    hal_storage = 1;
}

/* ---- E313: MIDI ---- */

/* The service's state as a test starts: nothing arrived, nothing waiting, nothing counted. */
static void midi_fresh(void)
{
    fresh();
    jim_service_midi.received = jim_service_midi.now = jim_service_midi.sent = jim_service_midi.dropped = 0;
    jim_service_midi_out = (jim_midi_out){ 0 };
    sv.midi_dropped = 0;
}

/* What the audio path does before a chunk: every action posted through the real reducer (state.c), whose MIDI_SENDs
 * land in the service's queue out. */
static void midi_reduced(void)
{
    static jim_state_work w;
    jim_state_init(&w);
    w.midi_out = &jim_service_midi_out;
    for (unsigned i = 0; i < posts; i++) {
        jim_state_reduce(&w, &posted[i]);
    }
    posts = 0;
}

/* E357: the sends to a module that declares them; isolated, the buses its call's exchange holds (the lent copy). */
/* E360: the album's name: given to a recorder that declares "album" (nothing else), asked from the main loop only;
 * isolated, through the call's queue, and an ask from a module without the album, or not a recorder, is refused. */
static void album_name_is_the_recorders(void)
{
    static const jim_module recorder = { .abi_version = JIM_MODULE_ABI_VERSION, .kind = JIM_MODULE_RECORDER,
                                         .id = "com.example.recorder", .name = "recorder" };
    fresh();
    (void)jim_services_album_name_asked();
    jim_module_config c = { 0 };
    caps = JIM_MODFILE_CAPS & ~JIM_MODFILE_CAP_ALBUM;
    jim_services_config(&recorder, &c);
    CHECK(c.album == 0);
    CHECK_EQ_I(jim_album_name(c.album), -1); /* the helper takes a null table */
    caps = JIM_MODFILE_CAP_ALBUM;
    jim_services_config(&hum, &c);
    CHECK(c.album == 0); /* not a recorder */
    jim_services_config(&recorder, &c);
    CHECK(c.album != 0 && c.album->state == &jim_service_album && c.album->name != 0);
    in_audio_path = 1;
    CHECK_EQ_I(jim_album_name(c.album), -1); /* not from the audio path */
    CHECK_EQ_I(jim_services_album_name_asked(), 0);
    in_audio_path = 0;
    CHECK_EQ_I(jim_album_name(c.album), 0);
    CHECK_EQ_I(jim_services_album_name_asked(), 1);
    CHECK_EQ_I(jim_services_album_name_asked(), 0); /* taken once */

    jim_services_isolated(&recorder, &c);
    CHECK(c.album != 0 && c.album->state == &jim_service_album);
    CHECK_EQ_I(jim_album_name(c.album), -1); /* no main-loop call open */
    asks_open = 1;
    CHECK_EQ_I(jim_album_name(c.album), 0);
    CHECK_EQ_I(jim_services_album_name_asked(), 0); /* not until the call has ended */
    asks_carried(&recorder);
    CHECK_EQ_I(jim_services_album_name_asked(), 1);
    asks_open = 1;
    CHECK_EQ_I(jim_album_name(c.album), 0);
    asks_carried(&hum); /* the same ask forged by a module that isn't a recorder */
    CHECK_EQ_I(jim_services_album_name_asked(), 0);
    caps = 0;
    asks_open = 1;
    CHECK_EQ_I(jim_album_name(c.album), 0);
    asks_carried(&recorder); /* by a recorder that didn't declare the album */
    CHECK_EQ_I(jim_services_album_name_asked(), 0);
    c.album = 0;
    caps = JIM_MODFILE_CAP_ALBUM;
    jim_services_isolated(&recorder, &c);
    CHECK(c.album == 0); /* isolating gives nothing that wasn't given */
    jim_services_forget(&recorder);
}

/* E362: the recorder tells its name (the album service's tell()) for the WAV: from the main loop only, cleaned (at
 * most JIM_ALBUM_NAME_MAX characters of ASCII 32-126, the spaces at its ends trimmed); isolated, through the call's
 * queue and only for a recorder that declared the album. A recorder put again has told nothing until it tells. */
static void album_tell_is_the_recorders(void)
{
    static const jim_module recorder = { .abi_version = JIM_MODULE_ABI_VERSION, .kind = JIM_MODULE_RECORDER,
                                         .id = "com.example.recorder", .name = "recorder" };
    fresh();
    jim_services_album_untold();
    jim_module_config c = { 0 };
    CHECK_EQ_I(jim_album_tell(c.album, "X"), -1); /* the helper takes a null table */
    caps = JIM_MODFILE_CAP_ALBUM;
    jim_services_config(&recorder, &c);
    CHECK(c.album != 0 && c.album->tell != 0);
    CHECK(jim_services_album_told() == 0);
    CHECK_EQ_I(jim_album_tell(c.album, 0), -1);
    in_audio_path = 1;
    CHECK_EQ_I(jim_album_tell(c.album, "LIVE 1"), -1); /* not from the audio path */
    in_audio_path = 0;
    CHECK(jim_services_album_told() == 0);
    CHECK_EQ_I(jim_album_tell(c.album, "  LIVE 1  "), 0);
    CHECK(jim_services_album_told() != 0 && jim_str_equal(jim_services_album_told(), "LIVE 1"));
    CHECK_EQ_I(jim_album_tell(c.album, "ABCDEFGHIJKLMNOPQRSTUVWXYZ"), 0);
    CHECK(jim_str_equal(jim_services_album_told(), "ABCDEFGHIJKLMNOP")); /* 16 at most */
    CHECK_EQ_I(jim_album_tell(c.album, "SIDE\nB"), 0);
    CHECK(jim_str_equal(jim_services_album_told(), "SIDE")); /* up to a character a name can't hold */
    CHECK_EQ_I(jim_album_tell(c.album, ""), 0);
    CHECK(jim_services_album_told() != 0 && jim_services_album_told()[0] == 0); /* told: unnamed */
    jim_services_album_untold();
    CHECK(jim_services_album_told() == 0);

    jim_services_isolated(&recorder, &c);
    CHECK(c.album != 0 && c.album->tell != 0);
    CHECK_EQ_I(jim_album_tell(c.album, "B SIDE"), -1); /* no main-loop call open */
    asks_open = 1;
    CHECK_EQ_I(jim_album_tell(c.album, "B SIDE"), 0);
    CHECK(jim_services_album_told() == 0); /* not until the call has ended */
    asks_carried(&recorder);
    CHECK(jim_services_album_told() != 0 && jim_str_equal(jim_services_album_told(), "B SIDE"));
    jim_services_album_untold();
    asks_open = 1;
    CHECK_EQ_I(jim_album_tell(c.album, "FORGED"), 0);
    asks_carried(&hum); /* forged by a module that isn't a recorder */
    CHECK(jim_services_album_told() == 0);
    caps = 0;
    asks_open = 1;
    CHECK_EQ_I(jim_album_tell(c.album, "FORGED"), 0);
    asks_carried(&recorder); /* by a recorder that didn't declare the album */
    CHECK(jim_services_album_told() == 0);
    caps = JIM_MODFILE_CAP_ALBUM;
    jim_services_forget(&recorder);
}

static void sends_only_with_the_capability(void)
{
    jim_module_config c = { 0 };
    caps = JIM_MODFILE_CAPS & ~JIM_MODFILE_CAP_SENDS;
    jim_services_config(&hum, &c);
    CHECK(c.sends == 0);
    caps = JIM_MODFILE_CAP_SENDS;
    jim_services_config(&hum, &c);
    CHECK(c.sends != 0 && c.sends->state == &jim_service_sends);
    jim_services_isolated(&hum, &c);
    CHECK(c.sends != 0 && c.sends->state == &jim_service_sends_lent);
    c.sends = 0;
    jim_services_isolated(&hum, &c);
    CHECK(c.sends == 0); /* isolating gives nothing that wasn't given */
}

/* issue #124: the USB out's streams to a module that declares "usb-out"; isolated, the copy its call's exchange holds */
static void usb_out_only_with_the_capability(void)
{
    jim_module_config c = { 0 };
    caps = JIM_MODFILE_CAPS & ~JIM_MODFILE_CAP_USB_OUT;
    jim_services_config(&hum, &c);
    CHECK(c.usb_out == 0);
    CHECK_EQ_I(jim_usb_out_add(0, 0, 0, 0, 0), 0); /* the helper takes a null state */
    caps = JIM_MODFILE_CAP_USB_OUT;
    jim_services_config(&hum, &c);
    CHECK(c.usb_out != 0 && c.usb_out->state == &jim_service_usb_out);
    jim_services_isolated(&hum, &c);
    CHECK(c.usb_out != 0 && c.usb_out->state == &jim_service_usb_out_lent);
    c.usb_out = 0;
    jim_services_isolated(&hum, &c);
    CHECK(c.usb_out == 0); /* isolating gives nothing that wasn't given */
}

/* Issue #127: a step is the calling place's module's, only with "history", only off the audio path; an isolated
 * module's is asked and carried, and only for the module at the place being called. */
static void history_only_with_the_capability(void)
{
    jim_module_config c = { 0 };
    stepped.calls = 0;
    slot_module = &hum;
    CHECK_EQ_I(jim_history_step(0, 1, "x"), -1); /* the helper takes a null table */
    caps = JIM_MODFILE_CAPS & ~JIM_MODFILE_CAP_HISTORY;
    jim_services_config(&hum, &c);
    CHECK(c.history == 0);
    caps = JIM_MODFILE_CAP_HISTORY;
    jim_services_config(&hum, &c);
    CHECK(c.history != 0);

    CHECK_EQ_I(jim_history_step(c.history, 7, "fold"), -1); /* no place is being called */
    jim_services_calling(2, 3);
    in_audio_path = 1;
    CHECK_EQ_I(jim_history_step(c.history, 7, "fold"), -1); /* not on the audio path */
    in_audio_path = 0;
    CHECK_EQ_I(jim_history_step(c.history, 0x10000u, "fold"), -1); /* an id is 16 bits */
    CHECK_EQ_I(stepped.calls, 0);
    CHECK_EQ_I(jim_history_step(c.history, 7, "fold"), 0);
    CHECK_EQ_I(stepped.calls, 1);
    CHECK(stepped.module == &hum && stepped.unit == 2 && stepped.place == 3 && stepped.id == 7);
    CHECK(jim_str_equal(stepped.module_name, "hum"));
    CHECK(jim_str_equal(stepped.name, "fold"));
    caps = 0; /* the module at the place without the capability */
    CHECK_EQ_I(jim_history_step(c.history, 7, "fold"), -1);
    caps = JIM_MODFILE_CAP_HISTORY;

    jim_services_isolated(&hum, &c); /* isolated: asked, then carried at the call's end */
    asks_open = 1;
    CHECK_EQ_I(jim_history_step(c.history, 9, "spin"), 0);
    CHECK_EQ_I(stepped.calls, 1);
    asks_carried(&hum);
    CHECK_EQ_I(stepped.calls, 2);
    CHECK(stepped.id == 9 && stepped.place == 3);
    CHECK(jim_str_equal(stepped.name, "spin"));
    asks_open = 1; /* another module's ask for this place is refused */
    CHECK_EQ_I(jim_history_step(c.history, 4, "spin"), 0);
    asks_carried(&drone);
    CHECK_EQ_I(stepped.calls, 2);
    jim_services_calling(JIM_UNITS, 0);
    asks_open = 1; /* carried after the place is let go: nobody's */
    CHECK_EQ_I(jim_history_step(c.history, 4, "spin"), 0);
    asks_carried(&hum);
    CHECK_EQ_I(stepped.calls, 2);

    /* wipe(): the place's steps all gone, by the same rules */
    wiped.calls = 0;
    CHECK_EQ_I(jim_history_wipe(0), -1);
    asks_open = 1;
    CHECK_EQ_I(jim_history_wipe(c.history), 0); /* isolated, nobody's place: asked, refused when carried */
    asks_carried(&hum);
    CHECK_EQ_I(wiped.calls, 0);
    jim_services_config(&hum, &c);
    CHECK_EQ_I(jim_history_wipe(c.history), -1); /* no place is being called */
    jim_services_calling(1, 2);
    in_audio_path = 1;
    CHECK_EQ_I(jim_history_wipe(c.history), -1);
    in_audio_path = 0;
    caps = 0;
    CHECK_EQ_I(jim_history_wipe(c.history), -1);
    caps = JIM_MODFILE_CAP_HISTORY;
    CHECK_EQ_I(wiped.calls, 0);
    CHECK_EQ_I(jim_history_wipe(c.history), 0);
    CHECK(wiped.calls == 1 && wiped.unit == 1 && wiped.place == 2);
    jim_services_isolated(&hum, &c);
    asks_open = 1;
    CHECK_EQ_I(jim_history_wipe(c.history), 0);
    asks_carried(&drone); /* another module's: refused */
    CHECK_EQ_I(wiped.calls, 1);
    asks_open = 1;
    CHECK_EQ_I(jim_history_wipe(c.history), 0);
    asks_carried(&hum);
    CHECK_EQ_I(wiped.calls, 2);
    jim_services_calling(JIM_UNITS, 0);
    slot_module = 0;
}

static void midi_only_with_the_capability(void)
{
    midi_fresh();
    jim_module_config c = { 0 };
    caps = JIM_MODFILE_CAPS & ~JIM_MODFILE_CAP_MIDI; /* every capability but midi */
    jim_services_config(&hum, &c);
    CHECK(c.midi == 0);
    CHECK_EQ_I(jim_midi_note_on(c.midi, 0, 60, 100), -1); /* the helpers take a null table */
    jim_midi_reader none;
    jim_midi_message m;
    jim_midi_open(&none, c.midi);
    jim_services_midi_in(0x90, 60, 100);
    CHECK_EQ_I(jim_midi_read(&none, &m), 0); /* and a reader of nothing reads nothing */
    caps = JIM_MODFILE_CAP_MIDI;
    jim_services_config(&hum, &c);
    CHECK(c.midi != 0 && c.midi->state == &jim_service_midi);
    CHECK_EQ_I(c.midi->state->listen, 0xFFFF); /* every channel is taken */
    CHECK_EQ_I(c.midi->state->send_channel, 0); /* the keys send on channel 1 */
    const jim_midi_service *direct = c.midi;
    jim_services_isolated(&hum, &c);
    CHECK(c.midi != 0 && c.midi != direct && c.midi->state == direct->state);
    c.midi = 0;
    jim_services_isolated(&hum, &c);
    CHECK(c.midi == 0); /* isolating gives nothing that wasn't given */
}

/* Every kind of message, sent by a module, through the reducer, out as its bytes, and those bytes back in as from
 * outside: the same message, field for field. Both ways of the table in jim/module.h, with nothing lost. */
typedef struct {
    uint8_t kind, channel, number;
    int32_t value;
    uint8_t wire[3];
} midi_case;
static const midi_case midi_cases[] = {
    { JIM_MIDI_NOTE_ON, 0, 60, 100, { 0x90, 60, 100 } },
    { JIM_MIDI_NOTE_ON, 15, 127, 1, { 0x9F, 127, 1 } },
    { JIM_MIDI_NOTE_ON, 9, 0, 127, { 0x99, 0, 127 } },
    { JIM_MIDI_NOTE_OFF, 0, 60, 0, { 0x80, 60, 0 } },
    { JIM_MIDI_NOTE_OFF, 3, 61, 64, { 0x83, 61, 64 } }, /* a release velocity */
    { JIM_MIDI_POLY_PRESSURE, 2, 72, 127, { 0xA2, 72, 127 } },
    { JIM_MIDI_CONTROL, 0, 1, 64, { 0xB0, 1, 64 } },
    { JIM_MIDI_CONTROL, 15, 127, 127, { 0xBF, 127, 127 } },
    { JIM_MIDI_CONTROL, 1, 74, 0, { 0xB1, 74, 0 } },
    { JIM_MIDI_PROGRAM, 4, 99, 0, { 0xC4, 99, 0 } },
    { JIM_MIDI_PRESSURE, 5, 0, 88, { 0xD5, 88, 0 } },
    { JIM_MIDI_BEND, 0, 0, 0, { 0xE0, 0, 64 } },
    { JIM_MIDI_BEND, 6, 0, -8192, { 0xE6, 0, 0 } },
    { JIM_MIDI_BEND, 6, 0, 8191, { 0xE6, 127, 127 } },
    { JIM_MIDI_BEND, 1, 0, 1, { 0xE1, 1, 64 } },
    { JIM_MIDI_BEND, 1, 0, -1, { 0xE1, 127, 63 } },
    { JIM_MIDI_CLOCK, 0, 0, 0, { 0xF8, 0, 0 } },
    { JIM_MIDI_START, 0, 0, 0, { 0xFA, 0, 0 } },
    { JIM_MIDI_CONTINUE, 0, 0, 0, { 0xFB, 0, 0 } },
    { JIM_MIDI_STOP, 0, 0, 0, { 0xFC, 0, 0 } },
};
#define MIDI_CASES (sizeof midi_cases / sizeof midi_cases[0])

static void midi_round_trip(int isolated)
{
    midi_fresh();
    jim_module_config c = { 0 };
    caps = JIM_MODFILE_CAP_MIDI;
    jim_services_config(&hum, &c);
    if (isolated) {
        jim_services_isolated(&hum, &c);
    }
    jim_midi_reader in;
    jim_midi_open(&in, c.midi);
    for (unsigned i = 0; i < MIDI_CASES; i++) {
        const midi_case *k = &midi_cases[i];
        uint8_t wire[3] = { 0xEE, 0xEE, 0xEE };
        jim_midi_message m;
        jim_services_tick(i); /* a new main-loop pass: a new ration of sends */
        CHECK_EQ_I(jim_midi_send(c.midi, k->kind, k->channel, k->number, k->value), 0);
        if (isolated) {
            CHECK_EQ_I(posts, 0); /* only its call's queue is written */
            call_ended(&hum);
        }
        CHECK_EQ_I(posts, 1);
        CHECK_EQ_I(posted[0].type, JIM_ACTION_HOST_MIDI_SEND);
        midi_reduced();
        CHECK_EQ_I(jim_services_midi_out(wire), 1);
        CHECK_EQ_I(wire[0], k->wire[0]);
        CHECK_EQ_I(wire[1], k->wire[1]);
        CHECK_EQ_I(wire[2], k->wire[2]);
        CHECK_EQ_I(jim_services_midi_out(wire), 0); /* one message, once */
        jim_service_midi.now = 1000u + i;
        jim_services_midi_in(wire[0], wire[1], wire[2]); /* and back in */
        CHECK_EQ_I(jim_midi_read(&in, &m), 1);
        CHECK_EQ_I(m.kind, k->kind);
        CHECK_EQ_I(m.channel, k->channel);
        CHECK_EQ_I(m.number, k->kind == JIM_MIDI_BEND || k->kind == JIM_MIDI_PRESSURE ? 0 : k->number);
        CHECK_EQ_I(m.kind == JIM_MIDI_BEND ? m.bend : m.value, k->value);
        CHECK_EQ_I(m.kind == JIM_MIDI_BEND ? m.value : m.bend, 0);
        CHECK_EQ_I(m.frame, 1000u + i); /* stamped with the frame it was taken at */
        CHECK_EQ_I(jim_midi_read(&in, &m), 0);
    }
    CHECK_EQ_I(in.lost, 0);
    CHECK_EQ_I(jim_service_midi.received, MIDI_CASES);
}

static void midi_every_kind_round_trips(void)
{
    midi_round_trip(0);
}

static void midi_every_kind_round_trips_isolated(void)
{
    midi_round_trip(1);
}

/* Every value of every data byte comes in as it was sent: all 16384 bends, all 128 x 128 notes and velocities. */
static void midi_in_loses_nothing(void)
{
    midi_fresh();
    jim_module_config c = { 0 };
    caps = JIM_MODFILE_CAP_MIDI;
    jim_services_config(&hum, &c);
    jim_midi_reader in;
    jim_midi_message m;
    jim_midi_open(&in, c.midi);
    unsigned wrong = 0;
    for (unsigned d1 = 0; d1 < 128u; d1++) {
        for (unsigned d2 = 0; d2 < 128u; d2++) {
            jim_services_midi_in(0xE3, (uint8_t)d1, (uint8_t)d2);
            wrong += !jim_midi_read(&in, &m) || m.kind != JIM_MIDI_BEND || m.channel != 3 ||
                     m.bend != (int32_t)(d1 | d2 << 7) - 8192;
            jim_services_midi_in(0x91, (uint8_t)d1, (uint8_t)d2);
            wrong += !jim_midi_read(&in, &m) || m.channel != 1 || m.number != d1 || m.value != d2 ||
                     m.kind != (d2 ? JIM_MIDI_NOTE_ON : JIM_MIDI_NOTE_OFF); /* velocity 0: the note off it means */
            jim_services_midi_in(0x81, (uint8_t)d1, (uint8_t)d2);
            wrong += !jim_midi_read(&in, &m) || m.kind != JIM_MIDI_NOTE_OFF || m.number != d1 || m.value != d2;
            jim_services_midi_in(0xF2, (uint8_t)d1, (uint8_t)d2);
            wrong += !jim_midi_read(&in, &m) || m.kind != JIM_MIDI_SONG_POSITION || m.bend != (int32_t)(d1 | d2 << 7);
        }
    }
    CHECK_EQ_I(wrong, 0);
    CHECK_EQ_I(in.lost, 0);
    /* what the table doesn't carry is left out: data bytes that aren't, running status, the system messages */
    const uint32_t before = jim_service_midi.received;
    jim_services_midi_in(0x90, 128, 1);
    jim_services_midi_in(0x90, 1, 200);
    jim_services_midi_in(0x3C, 0x40, 0);
    jim_services_midi_in(0xF0, 0, 0);
    jim_services_midi_in(0xF1, 0, 0);
    jim_services_midi_in(0xF3, 1, 0);
    jim_services_midi_in(0xF6, 0, 0);
    jim_services_midi_in(0xF7, 0, 0);
    jim_services_midi_in(0xFE, 0, 0);
    jim_services_midi_in(0xFF, 0, 0);
    CHECK_EQ_I(jim_service_midi.received, before);
}

/* Issue #73: a message is stamped with the frame count at the call, or with the count the platform caught it at:
 * a clock's time is when it came, not when the main loop came round to it. */
static void midi_in_keeps_the_frame_it_came_at(void)
{
    midi_fresh();
    jim_module_config c = { 0 };
    caps = JIM_MODFILE_CAP_MIDI;
    jim_services_config(&hum, &c);
    jim_midi_reader in;
    jim_midi_message m;
    jim_midi_open(&in, c.midi);
    jim_service_midi.now = 5000u;
    jim_services_midi_in(0xF8, 0, 0);
    CHECK(jim_midi_read(&in, &m) && m.kind == JIM_MIDI_CLOCK && m.frame == 5000u);
    jim_services_midi_in_at(0xF8, 0, 0, 4872u); /* caught a block ago, handed over now */
    CHECK(jim_midi_read(&in, &m) && m.kind == JIM_MIDI_CLOCK && m.frame == 4872u);
    jim_services_midi_in_at(0x92, 60, 100, 4744u);
    CHECK(jim_midi_read(&in, &m) && m.kind == JIM_MIDI_NOTE_ON && m.channel == 2 && m.frame == 4744u);
    jim_services_midi_in_at(0xF0, 0, 0, 1u); /* what the table doesn't carry is still left out */
    CHECK_EQ_I(jim_midi_read(&in, &m), 0);
    jim_service_midi.now = 0;
}

/* A burst longer than the ring: a reader that kept up lost nothing; one that didn't has the newest
 * JIM_MIDI_QUEUE - 1, in order, and a count of what it missed. Each reader has its own place. */
static void midi_overflow_is_counted(void)
{
    midi_fresh();
    jim_module_config c = { 0 };
    caps = JIM_MODFILE_CAP_MIDI;
    jim_services_config(&hum, &c);
    jim_midi_reader keeps_up, late;
    jim_midi_message m;
    jim_midi_open(&keeps_up, c.midi);
    jim_midi_open(&late, c.midi);
    unsigned got = 0;
    for (unsigned i = 0; i < 1000u; i++) {
        jim_services_midi_in(0xB0, (uint8_t)(i & 127u), (uint8_t)((i >> 7) & 127u));
        if (i % 50u == 49u) { /* a normal stream: read every 50 messages */
            while (jim_midi_read(&keeps_up, &m)) {
                CHECK_EQ_I(m.number | m.value << 7, got);
                got++;
            }
        }
    }
    CHECK_EQ_I(got, 1000);
    CHECK_EQ_I(keeps_up.lost, 0);
    got = 0;
    unsigned first = 0;
    while (jim_midi_read(&late, &m)) {
        const unsigned n = (unsigned)(m.number | m.value << 7);
        first = got ? first : n;
        CHECK_EQ_I(n, first + got);
        got++;
    }
    CHECK_EQ_I(got, JIM_MIDI_QUEUE - 1u);
    CHECK_EQ_I(first, 1000u - (JIM_MIDI_QUEUE - 1u));
    CHECK_EQ_I(late.lost, 1000u - (JIM_MIDI_QUEUE - 1u));
    /* exactly at the edge: JIM_MIDI_QUEUE - 1 behind loses nothing, one more loses one */
    for (unsigned i = 0; i < JIM_MIDI_QUEUE - 1u; i++) {
        jim_services_midi_in(0xB0, 1, (uint8_t)i);
    }
    CHECK_EQ_I(jim_midi_read(&late, &m), 1);
    CHECK_EQ_I(m.value, 0);
    CHECK_EQ_I(late.lost, 1000u - (JIM_MIDI_QUEUE - 1u));
    while (jim_midi_read(&late, &m)) {
    }
    for (unsigned i = 0; i < JIM_MIDI_QUEUE; i++) {
        jim_services_midi_in(0xB0, 1, (uint8_t)i);
    }
    CHECK_EQ_I(jim_midi_read(&late, &m), 1);
    CHECK_EQ_I(m.value, 1);
    CHECK_EQ_I(late.lost, 1000u - (JIM_MIDI_QUEUE - 1u) + 1u);
    /* the count wraps (2^32 messages) and the reader with it */
    jim_service_midi.received = 0xFFFFFFFEu;
    jim_midi_open(&late, c.midi);
    for (unsigned i = 0; i < 4u; i++) {
        jim_services_midi_in(0xB0, 2, (uint8_t)i);
    }
    for (unsigned i = 0; i < 4u; i++) {
        CHECK_EQ_I(jim_midi_read(&late, &m), 1);
        CHECK_EQ_I(m.value, i);
    }
    CHECK_EQ_I(jim_midi_read(&late, &m), 0);
    CHECK_EQ_I(late.lost, 0);
}

static void midi_sends_checked_and_bounded(void)
{
    midi_fresh();
    jim_module_config c = { 0 };
    caps = JIM_MODFILE_CAP_MIDI;
    jim_services_config(&hum, &c);
    /* refused, nothing posted: a channel, a number or a value out of range; a note on with velocity 0; what isn't
     * sent (song position, system exclusive, the kinds there aren't) */
    CHECK_EQ_I(jim_midi_note_on(c.midi, 16, 60, 100), -1);
    CHECK_EQ_I(jim_midi_note_on(c.midi, 0, 128, 100), -1);
    CHECK_EQ_I(jim_midi_note_on(c.midi, 0, 60, 128), -1);
    CHECK_EQ_I(jim_midi_note_on(c.midi, 0, 60, 0), -1);
    CHECK_EQ_I(jim_midi_send(c.midi, JIM_MIDI_NOTE_ON, 0, 60, -1), -1);
    CHECK_EQ_I(jim_midi_control(c.midi, 0, 128, 0), -1);
    CHECK_EQ_I(jim_midi_control(c.midi, 0, 1, 128), -1);
    CHECK_EQ_I(jim_midi_program(c.midi, 0, 128), -1);
    CHECK_EQ_I(jim_midi_pressure(c.midi, 0, 128), -1);
    CHECK_EQ_I(jim_midi_poly_pressure(c.midi, 0, 60, 128), -1);
    CHECK_EQ_I(jim_midi_bend(c.midi, 0, 8192), -1);
    CHECK_EQ_I(jim_midi_bend(c.midi, 0, -8193), -1);
    CHECK_EQ_I(jim_midi_send(c.midi, JIM_MIDI_SONG_POSITION, 0, 0, 0), -1);
    CHECK_EQ_I(jim_midi_send(c.midi, 0xF0, 0, 0, 0), -1);
    CHECK_EQ_I(jim_midi_send(c.midi, 0xFE, 0, 0, 0), -1);
    CHECK_EQ_I(jim_midi_send(c.midi, 0xFF, 0, 0, 0), -1);
    CHECK_EQ_I(jim_midi_send(c.midi, 0x100, 0, 0, 0), -1);
    CHECK_EQ_I(jim_midi_send(c.midi, 0, 0, 0, 0), -1);
    CHECK_EQ_I(jim_midi_send(c.midi, 7, 0, 0, 0), -1);
    CHECK_EQ_I(jim_midi_send(c.midi, 0xF, 0, 0, 0), -1);
    CHECK_EQ_I(jim_midi_realtime(c.midi, JIM_MIDI_NOTE_ON), -1);
    CHECK_EQ_I(posts, 0);
    /* from the main loop: JIM_MIDI_SENDS_A_PASS a pass, all modules together; the next pass, again */
    for (unsigned i = 0; i < JIM_MIDI_SENDS_A_PASS; i++) {
        CHECK_EQ_I(jim_midi_control(c.midi, 0, 1, i), 0);
    }
    CHECK_EQ_I(jim_midi_control(c.midi, 0, 1, 99), -1);
    CHECK_EQ_I(posts, JIM_MIDI_SENDS_A_PASS);
    jim_services_tick(1);
    CHECK_EQ_I(jim_midi_control(c.midi, 0, 1, 99), 0);
    /* from the audio path: the core's own queue there is the bound (16 a chunk) */
    posts = 0;
    in_audio_path = 1;
    for (unsigned i = 0; i < 16u; i++) {
        CHECK_EQ_I(jim_midi_realtime(c.midi, JIM_MIDI_CLOCK), 0);
    }
    CHECK_EQ_I(jim_midi_realtime(c.midi, JIM_MIDI_CLOCK), -1); /* the queue full: said */
    in_audio_path = 0;
    /* the queue out holds JIM_MIDI_OUT: over that a message is dropped and counted, the rest go out in order */
    midi_fresh();
    for (unsigned i = 0; i < JIM_MIDI_OUT + 5u; i++) {
        posted[0] = (jim_action){ JIM_ACTION_HOST_MIDI_SEND, 0, 0, JIM_MIDI_ACTION(0xB0, 1, i) };
        posts = 1;
        midi_reduced();
    }
    jim_services_tick(2);
    CHECK_EQ_I(jim_service_midi.dropped, 5);
    uint8_t wire[3];
    for (unsigned i = 0; i < JIM_MIDI_OUT; i++) {
        CHECK_EQ_I(jim_services_midi_out(wire), 1);
        CHECK_EQ_I(wire[2], i);
    }
    CHECK_EQ_I(jim_services_midi_out(wire), 0);
    jim_services_midi_counted(JIM_MIDI_OUT, 2); /* what os.c says of the platform's side and the keys' own queue */
    CHECK_EQ_I(jim_service_midi.sent, JIM_MIDI_OUT);
    CHECK_EQ_I(jim_service_midi.dropped, 7);
}

/* An isolated module's queue written by hand: without the capability nothing is posted; with it, only a message a
 * module may send, and no more a pass than a privileged module's. The reducer refuses the same on its own. */
static void midi_forged_requests_are_refused(void)
{
    midi_fresh();
    const jim_action good = { JIM_ACTION_HOST_MIDI_SEND, 0, 0, JIM_MIDI_ACTION(0x90, 60, 100) };
    caps = 0;
    CHECK_EQ_I(jim_services_request(&hum, &good), -1);
    caps = JIM_MODFILE_CAPS & ~JIM_MODFILE_CAP_MIDI;
    CHECK_EQ_I(jim_services_request(&hum, &good), -1);
    CHECK_EQ_I(posts, 0);
    caps = JIM_MODFILE_CAP_MIDI;
    static const uint32_t bad[] = {
        0x00000000u, /* no status */
        0x0000407Fu, /* a data byte for a status */
        0x00643CF0u, /* system exclusive's start */
        0x000000F7u, 0x000000F1u, 0x000000F2u, 0x000000F3u, 0x000000F6u, 0x000000FEu, 0x000000FFu,
        0x000001F8u, /* the clock with a data byte */
        0x00648090u, /* a note over 127 */
        0x00803C90u, /* a velocity over 127 */
        0x00003C90u, /* a note on with velocity 0 */
        0x000105C0u, /* a program change with a third byte */
        0x000140D0u, /* a channel pressure with one */
        0x01643C90u, /* a fourth byte */
        0xFFFFFFFFu,
    };
    for (unsigned i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        const jim_action forged = { JIM_ACTION_HOST_MIDI_SEND, 0, 0, (int32_t)bad[i] };
        CHECK_EQ_I(jim_services_request(&hum, &forged), -1);
        CHECK_EQ_I(jim_state_midi_ok(bad[i]), 0);
        posted[0] = forged; /* and had it reached the reducer: nothing goes out */
        posts = 1;
        midi_reduced();
    }
    uint8_t wire[3];
    CHECK_EQ_I(jim_services_midi_out(wire), 0);
    CHECK_EQ_I(jim_service_midi_out.dropped, 0);
    for (unsigned i = 0; i < JIM_MIDI_SENDS_A_PASS; i++) {
        CHECK_EQ_I(jim_services_request(&hum, &good), 0);
    }
    CHECK_EQ_I(jim_services_request(&hum, &good), -1); /* a pass's ration, whatever the queue held */
    CHECK_EQ_I(posts, JIM_MIDI_SENDS_A_PASS);
    for (unsigned i = 0; i < posts; i++) {
        CHECK_EQ_I(posted[i].from, 0); /* nobody is named: no state follows a send */
    }
    /* a reducer with nowhere to put a message (a host without the service) changes nothing */
    jim_state_work w;
    jim_state_init(&w);
    jim_state_reduce(&w, &good);
    CHECK(w.midi_out == 0);
}

int main(void)
{
    RUN(midi_only_with_the_capability);
    RUN(sends_only_with_the_capability);
    RUN(usb_out_only_with_the_capability);
    RUN(history_only_with_the_capability);
    RUN(album_name_is_the_recorders);
    RUN(album_tell_is_the_recorders);
    RUN(midi_every_kind_round_trips);
    RUN(midi_every_kind_round_trips_isolated);
    RUN(midi_in_loses_nothing);
    RUN(midi_in_keeps_the_frame_it_came_at);
    RUN(midi_overflow_is_counted);
    RUN(midi_sends_checked_and_bounded);
    RUN(midi_forged_requests_are_refused);
    RUN(expression_shapes_are_checked);
    RUN(expression_shapes_isolated);
    RUN(transport_only_with_the_capability);
    RUN(transport_requests_checked_and_posted);
    RUN(transport_isolated_requests_need_the_capability);
    RUN(own_tables_are_kept_and_given_back);
    RUN(screen_only_with_the_capability);
    RUN(screen_follows_the_ui_and_the_platform);
    RUN(screen_set_checked_and_posted);
    RUN(system_only_with_the_capability);
    RUN(system_follows_the_memory);
    RUN(radio_only_with_the_capability_and_a_receiver);
    RUN(radio_requests_checked_and_posted);
    RUN(radio_deemphasis_handed_on);
    RUN(radio_isolated_requests_need_the_capability);
    RUN(radio_state_follows_the_receiver);
    RUN(power_only_with_the_capability_and_a_battery);
    RUN(power_has_the_gauges_charge);
    RUN(power_follows_the_signals_and_the_platform);
    RUN(time_only_with_the_capability);
    RUN(time_follows_the_clock);
    RUN(time_set_only_declared_and_with_a_clock);
    RUN(time_set_checked_and_posted);
    RUN(time_set_handed_to_the_clock);
    RUN(input_only_with_the_capability);
    RUN(input_requests_checked_and_posted);
    RUN(input_isolated_requests_need_the_capability);
    RUN(input_cable_follows_the_jacks);
    RUN(output_only_with_the_capability);
    RUN(output_follows_the_signals_and_the_platform);
    RUN(levels_only_with_the_capability);
    RUN(storage_only_declared_and_with_a_storage);
    RUN(storage_privileged_waits_for_the_main_loop);
    RUN(storage_writes_are_not_rationed);
    RUN(storage_isolated_is_asked_and_carried_after_the_call);
    RUN(storage_forged_asks_are_refused);
    RUN(storage_grows_one_at_a_time);
    RUN(storage_grows_isolated);
    RUN(samples_and_motion_only_with_their_capabilities);
    RUN(samples_isolated_are_asked_and_bounded);
    RUN(the_song_is_the_multitracks);
    return test_summary();
}
