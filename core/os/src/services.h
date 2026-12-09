/* The services (ADR 0020, section 2; jim/module.h's jim_*_service): what a module uses from the OS, each a small table
 * in its config, given only to a module declaring its capability. Private to the core (services.c). The log is log.c's.
 *
 * Each service's state is a struct here that the core keeps current (the main loop from the platform and the signals,
 * the audio path what it decides or measures), read by modules anywhere. Its requests become actions only the core may
 * post (state.h's JIM_ACTION_HOST_*), so the reducer (ADR 0012) stays the one place that decides: a privileged module's
 * table posts them directly, an isolated module's leaves them in its call's queue (isolate.c), and the core takes them
 * after the call if the module declared the capability. */
#ifndef JIM_OS_SERVICES_H
#define JIM_OS_SERVICES_H

#include <stdint.h>

#include "jim/module.h"

/* The states, as modules read them. Written by services.c (main loop) but for what the audio path decides or measures
 * (audio.c). */
extern jim_radio_status jim_service_radio;
extern jim_power_status jim_service_power;
extern jim_time_status jim_service_time;
/* The input's: route, monitor and the gains published by the audio path before each chunk (audio.c, from the reducer's),
 * the peak measured there; the cable is the main loop's. */
extern jim_input_status jim_service_input;
/* The output's: the main loop's but the peak, which the audio path measures once a module has been given the service
 * (jim_audio_meter_output). */
extern jim_output_status jim_service_output;
/* The transport's (E257): the audio path's alone, published from the reducer's before each chunk under its serial. */
extern jim_transport_status jim_service_transport;
/* The screen's and the system's (E258, E259): the main loop's. */
extern jim_screen_status jim_service_screen;
extern jim_system_status jim_service_system;

/* At start (jim_os_start): which services this platform has, their states at their starting values. */
void jim_services_init(uint32_t now_ms);
/* Main loop, every pass, after the signals are fed from the shared state: the states kept current from the platform
 * and the signals, the services' own signals fed, their requests carried out. */
void jim_services_tick(uint32_t now_ms);
/* What `m` is given at init: each service it declared (jim_os_module_capabilities) and this platform has, else null. */
void jim_services_config(const jim_module *m, jim_module_config *config);
/* The same for an isolated module (isolate.c's jim_isolate_config): tables whose requests go through its call's queue. */
void jim_services_isolated(jim_module_config *config);
/* An isolated call's request, after the call (isolate.c): posted if it is a service's request and `who` declared that
 * service's capability; a transport's as asked by `who`. 0, or -1 refused. Main loop or the audio path. */
struct jim_action;
int jim_services_request(const jim_module *who, const struct jim_action *a);
/* `m` is being unloaded (modules.c): the tables that were its own (the transport's, the system's) are free for the next
 * module, once the others have been taken. Main loop. */
void jim_services_forget(const jim_module *m);
/* The receiver is to be asked how it is now (the input's route became the radio: os.c). */
void jim_services_radio_asked(void);

#endif
