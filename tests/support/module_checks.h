/*
 * What every module's test asks of its descriptor (jim/module.h), once: the ABI it was built for, its kind, a state
 * that fits the test's memory, and names the screen has room for (a setting's and each of its choices': at most
 * JIM_NAME_MAX letters). A module's own test keeps only what is its own: which settings it names, its keys, its taps.
 * Header-only, so each module's test program has it.
 */
#ifndef JIM_TEST_MODULE_CHECKS_H
#define JIM_TEST_MODULE_CHECKS_H

#include "jim/module.h"
#include "support/test.h"

static inline uint32_t jim_test_length(const char *text)
{
    uint32_t length = 0;
    while (text && text[length]) {
        length++;
    }
    return length;
}

/* `state_capacity`: the bytes the test gives the state (0: not checked here). */
static inline void jim_test_descriptor(const jim_module *m, int kind, uint32_t state_capacity)
{
    CHECK_EQ_I(m->abi_version, JIM_MODULE_ABI_VERSION);
    CHECK_EQ_I(m->kind, kind);
    CHECK(state_capacity == 0 || m->state_size <= state_capacity);
    for (uint32_t i = 0; i < JIM_PARAM_COUNT; i++) {
        CHECK(jim_test_length(m->params[i].name) <= JIM_NAME_MAX);
        for (const char *const *c = m->choices[i]; c && *c; c++) {
            CHECK(jim_test_length(*c) <= JIM_NAME_MAX);
        }
    }
}

/* Settings first .. first + count - 1 all have names. */
static inline void jim_test_named(const jim_module *m, uint32_t first, uint32_t count)
{
    for (uint32_t i = first; i < first + count; i++) {
        CHECK(m->params[i].name != 0);
    }
}

#endif
