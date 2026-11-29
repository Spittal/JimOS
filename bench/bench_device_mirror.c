/*
 * The device measurement (device_measure.c) run in the simulator: the
 * reference half of M1.6. The OP-1 runs the same object code inside an
 * Opus 2 plugin; dividing its figures by these gives the hardware ratio.
 * The hashes must match the device's, or the two did different work.
 * Simulator cycles: instruction-level estimate (docs/architecture.md).
 */
#include "device_measure.h"
#include "jim/platform/sim.h"

static jim_measure measure;

static void put_field(const char *label, uint32_t value)
{
    jim_sim_puts(label);
    jim_sim_put_u32(value);
}

int main(void)
{
    if (jim_measure_init(&measure) != 0) {
        jim_sim_puts("init failed\n");
        return 1;
    }
    while (!jim_measure_step(&measure)) {
    }
    if (measure.error) {
        jim_sim_puts("run failed\n");
        return 1;
    }
    jim_sim_puts("device mirror, cycles per 32-frame block (simulator estimate)\n");
    put_field("timer overhead ", measure.overhead);
    jim_sim_puts("\n");
    int failed = 0;
    for (uint32_t i = 0; i < JIM_MEASURE_CASES; i++) {
        const jim_measure_result *r = &measure.results[i];
        jim_sim_puts(r->engine);
        jim_sim_puts(" ");
        jim_sim_puts(r->scenario);
        put_field(" | first attack ", r->first_attack_mean);
        put_field(" sustain ", r->first_sustain_mean);
        put_field(" min ", r->first_sustain_min);
        put_field(" | second attack ", r->second_attack_mean);
        put_field(" sustain ", r->second_sustain_mean);
        put_field(" min ", r->second_sustain_min);
        put_field(" | worst ", r->first_worst);
        jim_sim_puts(" | hash ");
        jim_sim_put_hex32(r->hash);
        put_field(" mismatches ", r->mismatches);
        jim_sim_puts("\n");
        failed |= r->mismatches != 0;
    }
    jim_sim_puts("kernels, 256 frames, best of 8 (cold cycles, warm cycles, loop start mod 32, hash)\n");
    for (uint32_t k = 0; k < JIM_MEASURE_KERNELS; k++) {
        jim_sim_puts(jim_measure_kernel_names[k]);
        put_field(" ", measure.kernel_cold[k]);
        put_field(" ", measure.kernel_warm[k]);
        put_field(" a", (uint32_t)jim_measure_kernel_loops[k] & 31u);
        jim_sim_puts(" ");
        jim_sim_put_hex32(measure.kernel_hash[k]);
        jim_sim_puts("\n");
    }
    /* The three sine mix schedules must compute the same thing. */
    failed |= measure.kernel_hash[0] != measure.kernel_hash[2] || measure.kernel_hash[1] != measure.kernel_hash[2] ||
              measure.kernel_hash[3] != measure.kernel_hash[2] || measure.kernel_mismatches != 0;
    return failed;
}
