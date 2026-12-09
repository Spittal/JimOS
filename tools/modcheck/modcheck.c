/* jimos-modcheck (host only; E250): the loader's own check of a module file (jim_modfile_check: its structure, and its
 * code and relocations, jim_modfile_scan), run on this computer over the files named: what the unit would say of each.
 * tools/test_modcheck.py uses it to show the loader refuses what mkjmod refuses.
 *
 *   jimos-modcheck FILE...     "FILE: ok" or "FILE: refused: <why>" a line; exit 1 if any was refused, 2 on a bad call
 */
#include "jim/modfile.h"

#include <stdio.h>

static uint8_t file[JIM_MODFILE_HOST_MAX];

int main(int argc, char **argv)
{
    if (argc < 2) {
        fprintf(stderr, "usage: jimos-modcheck FILE...\n");
        return 2;
    }
    int refused = 0;
    for (int i = 1; i < argc; i++) {
        FILE *in = fopen(argv[i], "rb");
        if (!in) {
            fprintf(stderr, "jimos-modcheck: can't read %s\n", argv[i]);
            return 2;
        }
        const size_t n = fread(file, 1, sizeof file, in);
        fclose(in);
        jim_modfile_info info;
        const char *why = jim_modfile_check(file, (uint32_t)n, &info);
        printf("%s: %s%s\n", argv[i], why ? "refused: " : "ok", why ? why : "");
        refused |= why != 0;
    }
    return refused;
}
