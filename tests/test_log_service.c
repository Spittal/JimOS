/* The log service (ADR 0020, E240; core/os/src/log.c): given only with the capability, a line prefixed with the module's
 * id, cleaned and cut, rate-limited per module with the suppressed lines counted, the audio path's lines queued for the
 * main loop (every write is queued, written out by the main loop's next pass). log.c compiled here alone, with the three things it asks of the rest of the core stubbed. */
#include "../core/os/src/log.c"

#include "support/test.h"

static uint32_t caps;
static int in_audio;
static char last_module[80], last_text[160];
static uint32_t last_level, lines;

uint32_t jim_os_module_capabilities(const jim_module *m)
{
    (void)m;
    return caps;
}

int jim_audio_in_path(void)
{
    return in_audio;
}

void jim_hal_log(jim_log_level level, const char *module, const char *text)
{
    jim_str_copy(last_module, (int)sizeof last_module, module);
    jim_str_copy(last_text, (int)sizeof last_text, text);
    last_level = (uint32_t)level;
    lines++;
}

static const jim_module hum = { .abi_version = JIM_MODULE_ABI_VERSION, .kind = JIM_MODULE_SYNTH, .id = "com.example.hum",
                                .name = "hum" };
static const jim_module hum_again = { .abi_version = JIM_MODULE_ABI_VERSION, .kind = JIM_MODULE_SYNTH,
                                      .id = "com.example.hum", .name = "hum" };
static const jim_module other = { .abi_version = JIM_MODULE_ABI_VERSION, .kind = JIM_MODULE_SYNTH,
                                  .id = "com.example.other", .name = "other" };

static uint32_t now = 1000;

static void only_with_the_capability(void)
{
    caps = 0;
    CHECK(jim_log_given(&hum) == 0);
    CHECK_EQ_I(jim_log(0, JIM_LOG_INFO, "nobody hears"), -1); /* the helper checks for null */
    caps = JIM_MODFILE_CAP_LOG;
    const jim_log_service *log = jim_log_given(&hum);
    CHECK(log != 0);
    CHECK(jim_log_given(&hum_again) == log); /* a new file of the same id: the same table */
    CHECK(jim_log_given(&other) != log);
}

static void a_line_named_cleaned_and_cut(void)
{
    caps = JIM_MODFILE_CAP_LOG;
    jim_log_tick(now);
    const jim_log_service *log = jim_log_given(&other);
    lines = 0;
    CHECK_EQ_I(jim_log(log, JIM_LOG_WARN, "hello\nfake: line"), 0);
    CHECK_EQ_I(lines, 0); /* queued: never written on the module's stack */
    jim_log_tick(now);
    CHECK_EQ_I(lines, 1);
    CHECK(jim_str_equal(last_module, "com.example.other"));
    CHECK(jim_str_equal(last_text, "hello fake: line")); /* no second line forged */
    CHECK_EQ_I(last_level, JIM_LOG_WARN);
    char longer[100];
    for (int i = 0; i < 99; i++) {
        longer[i] = (char)('a' + i % 26);
    }
    longer[99] = 0;
    CHECK_EQ_I(jim_log(log, 7u, longer), 0);
    jim_log_tick(now);
    CHECK_EQ_I(last_level, JIM_LOG_ERROR); /* an unknown level is the highest */
    int n = 0;
    while (last_text[n]) {
        n++;
    }
    CHECK_EQ_I(n, JIM_LOG_LINE_MAX);
}

static void rate_limited_with_a_count(void)
{
    caps = JIM_MODFILE_CAP_LOG;
    static const jim_module noisy = { .abi_version = JIM_MODULE_ABI_VERSION, .kind = JIM_MODULE_SYNTH,
                                      .id = "com.example.noisy", .name = "noisy" };
    now += 5000;
    jim_log_tick(now);
    const jim_log_service *log = jim_log_given(&noisy);
    lines = 0;
    for (unsigned i = 0; i < JIM_LOG_BURST + 2u; i++) { /* queued: the rate is the main loop's to apply */
        CHECK_EQ_I(jim_log(log, JIM_LOG_INFO, i < JIM_LOG_BURST ? "burst" : "too many"), 0);
    }
    jim_log_tick(now);
    CHECK_EQ_I(lines, JIM_LOG_BURST);
    now += 1000u / JIM_LOG_RATE; /* one line's worth */
    jim_log_tick(now);            /* the count said by the main loop, a token or not */
    CHECK_EQ_I(lines, JIM_LOG_BURST + 1u);
    CHECK(jim_str_equal(last_text, "2 lines suppressed (over its rate)"));
    CHECK(jim_str_equal(last_module, "com.example.noisy"));
    CHECK_EQ_I(jim_log(log, JIM_LOG_INFO, "back"), 0);
    CHECK_EQ_I(jim_log(log, JIM_LOG_INFO, "over again"), 0);
    jim_log_tick(now);
    CHECK(jim_str_equal(last_text, "back"));
    now += 60000; /* a quiet minute: a full bucket, never more */
    jim_log_tick(now);
    CHECK(jim_str_equal(last_text, "1 line suppressed (over its rate)"));
    lines = 0;
    for (unsigned i = 0; i < JIM_LOG_BURST + 5u; i++) {
        (void)jim_log(log, JIM_LOG_INFO, "again");
    }
    jim_log_tick(now);
    CHECK_EQ_I(lines, JIM_LOG_BURST);
    lines = 0;
    for (unsigned i = 0; i < MAIN_LINES + 3u; i++) { /* more than a pass's queue holds: the rest lost, and said */
        (void)jim_log(log, JIM_LOG_INFO, "flood");
    }
    now += 60000;
    jim_log_tick(now);
    CHECK_EQ_I(lines, JIM_LOG_BURST + 2u); /* a bucket's worth, the suppressed count, the lost count */
    CHECK(jim_str_equal(last_text, "3 module lines from the main loop lost (its queue was full)"));
}

static void the_audio_path_queues(void)
{
    caps = JIM_MODFILE_CAP_LOG;
    static const jim_module loud = { .abi_version = JIM_MODULE_ABI_VERSION, .kind = JIM_MODULE_EFFECT,
                                     .id = "com.example.loud", .name = "loud" };
    now += 5000;
    jim_log_tick(now);
    const jim_log_service *log = jim_log_given(&loud);
    lines = 0;
    in_audio = 1;
    for (unsigned i = 0; i < AUDIO_LINES; i++) {
        CHECK_EQ_I(jim_log(log, JIM_LOG_INFO, "from process"), 0);
    }
    CHECK_EQ_I(jim_log(log, JIM_LOG_INFO, "no room"), -1);
    CHECK_EQ_I(jim_log_from(&loud, JIM_LOG_INFO, "an isolated call's"), -1); /* the same queue, full */
    CHECK_EQ_I(lines, 0); /* nothing written from the audio path */
    in_audio = 0;
    jim_log_tick(now);
    CHECK_EQ_I(lines, AUDIO_LINES + 1u);
    CHECK(jim_str_equal(last_module, "log"));
    CHECK(jim_str_equal(last_text, "2 module lines from the audio path lost (its queue was full)"));
    CHECK_EQ_I(jim_log_from(&loud, JIM_LOG_INFO, "found by its descriptor"), 0);
    jim_log_tick(now);
    CHECK(jim_str_equal(last_module, "com.example.loud"));
    CHECK_EQ_I(jim_log_from(&hum_again, JIM_LOG_INFO, "x"), 0); /* the descriptor it was last given to */
    CHECK_EQ_I(jim_log_from(&hum, JIM_LOG_INFO, "x"), -1);
    static const jim_module never = { .abi_version = JIM_MODULE_ABI_VERSION, .kind = JIM_MODULE_SYNTH,
                                      .id = "com.example.never", .name = "never" };
    CHECK_EQ_I(jim_log_from(&never, JIM_LOG_INFO, "not given a log"), -1);
}

static void a_full_table_gives_none(void)
{
    caps = JIM_MODFILE_CAP_LOG;
    static jim_module many[LOG_MODULES];
    static char ids[LOG_MODULES][24];
    unsigned given = 0;
    jim_log_tick(now); /* the last test's lines out */
    lines = 0;
    for (unsigned i = 0; i < LOG_MODULES; i++) {
        jim_str_copy(ids[i], (int)sizeof ids[i], "com.example.m");
        char n[12];
        jim_decimal(n, (int32_t)i);
        jim_str_append(ids[i], (int)sizeof ids[i], n);
        many[i].id = ids[i];
        given += jim_log_given(&many[i]) != 0;
    }
    jim_log_tick(now);
    CHECK(given < LOG_MODULES); /* the earlier tests took some */
    CHECK_EQ_I(lines, 1);       /* said once */
    CHECK(jim_log_given(&hum) != 0); /* one already given keeps its table */
}

int main(void)
{
    RUN(only_with_the_capability);
    RUN(a_line_named_cleaned_and_cut);
    RUN(rate_limited_with_a_count);
    RUN(the_audio_path_queues);
    RUN(a_full_table_gives_none);
    return test_summary();
}
