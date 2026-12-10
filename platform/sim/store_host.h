/* The simulator's storage (store_host.c). */
#ifndef JIM_SIM_STORE_HOST_H
#define JIM_SIM_STORE_HOST_H

#include <stdint.h>

/* Opens the store: `dir`, kept; or null, a new temporary directory removed at exit. 0, or -1. */
int jim_sim_store_open(const char *dir);
/* E303: the storage slow (a read or a write taken every `slow_ms` only; 0: as fast as it is) or failing. */
void jim_sim_store_trouble(uint32_t slow_ms, int fail);
/* Its directory on this computer. */
const char *jim_sim_store_root(void);
/* main.c: the simulated time (ms since start), for the storage page's "reading storage" (jim_hal_storage_info). */
uint32_t jim_sim_now_ms(void);

#endif
