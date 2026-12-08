/* The FM receiver, an Si47xx at 0x11 (E208-E210): powered up, tuned and scanned through SAFETY.md S4's listed
 * commands only. Main loop only. */
#ifndef JIM_OP1_RADIO_H
#define JIM_OP1_RADIO_H

#include <stdint.h>

/* From the next poll: power up, the revision, TE-BOOT's properties, its tune, then the band scanned and the
 * strongest station tuned. Each step logged ("radio"). */
void jim_radio_start(void);
/* A step, never waiting in place. */
void jim_radio_poll(uint32_t now_ms);

#endif
