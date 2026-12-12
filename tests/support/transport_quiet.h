/*
 * A transport service (ADR 0020, E257) for a test or a benchmark that only wants a module to read a clock: its state
 * is the test's to set, its requests are taken and do nothing. A test that wants the requests carried out uses
 * the module host's transport alone (module_host.h: jim_host_transport_alone), which runs the core's reducer.
 *
 *     static jim_transport_status song;
 *     static const jim_transport_service transport = JIM_TRANSPORT_QUIET(&song);
 *     const jim_module_config config = { .max_frames = 64, .transport = &transport };
 */
#ifndef JIM_TEST_TRANSPORT_QUIET_H
#define JIM_TEST_TRANSPORT_QUIET_H

#include "jim/module.h"

static inline int quiet_value(const jim_transport_service *t, uint32_t value)
{
    (void)t, (void)value;
    return 0;
}
static inline int quiet_none(const jim_transport_service *t)
{
    (void)t;
    return 0;
}
static inline int quiet_flag(const jim_transport_service *t, int on)
{
    (void)t, (void)on;
    return 0;
}
static inline int quiet_groove(const jim_transport_service *t, uint32_t type, int amount)
{
    (void)t, (void)type, (void)amount;
    return 0;
}

#define JIM_TRANSPORT_QUIET(status)                                                                                    \
    { (status), 1, quiet_value, quiet_value, quiet_value, quiet_none, quiet_none, quiet_flag, quiet_flag, quiet_value, \
      quiet_groove }

#endif
