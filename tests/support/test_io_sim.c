#include "jim/platform/sim.h"
#include "test.h"

void test_print(const char *text)
{
    jim_sim_puts(text);
}
