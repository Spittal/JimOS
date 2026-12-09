/* The core's export table (ADR 0018): every name in core/os/exports.def and where it is, sorted by name, for the module
 * loader (jim/modfile.h). Blackfin only: the names include the compiler's own helpers (__divsi3...). Its names and
 * the table are read only when a module file loads, so they live in SDRAM on the unit (L1 is full). */
#include <stdint.h>

/* jim_export (jim/modfile.h), declared here alone: that header brings the DSP headers, whose real declarations of
 * these names would clash with the byte arrays below. The same layout. */
typedef struct {
    const char *name;
    const void *address;
} export_entry;

#if defined(__bfin__)
#define EXPORT_DATA __attribute__((section(".sdram_rodata")))
#else
#define EXPORT_DATA
#endif

/* Declared as bytes: only the address is taken, never the type (functions and tables alike). */
#define JIM_EXPORT(name) extern char name[];
extern const export_entry jim_exports[];
extern const uint32_t jim_export_count;
#include "../exports.def"
#undef JIM_EXPORT

#define JIM_EXPORT(name) static const char name_##name[] EXPORT_DATA = #name;
#include "../exports.def"
#undef JIM_EXPORT

const export_entry jim_exports[] EXPORT_DATA = {
#define JIM_EXPORT(name) { name_##name, name },
#include "../exports.def"
#undef JIM_EXPORT
};
const uint32_t jim_export_count EXPORT_DATA = sizeof jim_exports / sizeof jim_exports[0];
