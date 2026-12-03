/* The simulator's storage (store_host.c). */
#ifndef JIM_SIM_STORE_HOST_H
#define JIM_SIM_STORE_HOST_H

/* Opens the store: `dir`, kept; or null, a new temporary directory removed at exit. 0, or -1. */
int jim_sim_store_open(const char *dir);
/* Its directory on this computer. */
const char *jim_sim_store_root(void);

#endif
