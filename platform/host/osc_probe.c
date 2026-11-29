/*
 * jimos-osc-probe: write bare sawtooth oscillators to WAV files for
 * analysis (tools/audio_stats.py --tone), with no engine, filter or envelope.
 *
 *   jimos-osc-probe <midi-note> <out-prefix>
 *       <prefix>-naive.wav     naive sawtooth at 44.1 kHz
 *       <prefix>-blep.wav      polyBLEP sawtooth at 44.1 kHz (jim/dsp/osc_blep.h)
 *       <prefix>-naive2x.wav   naive at 88.2 kHz, decimated: the stock firmware's
 *                              apparent scheme (op1-sdk: voices at 88.2 kHz,
 *                              decimation removes 22-44 kHz)
 *       <prefix>-blep2x.wav    polyBLEP at 88.2 kHz, decimated
 *       <prefix>-blep4fx.wav   the same in fixed point (jim_blep4_saw, E13)
 *       <prefix>-blep4.wav     4-point polyBLEP (integrated cubic B-spline) at
 *                              44.1 kHz, in floating point: a quality reference
 *                              for deciding whether a fixed-point version is worth it
 *
 * The decimator is a host-only floating-point reference (a 127-tap Kaiser
 * windowed half-band, about -100 dB stopband): better than anything the
 * device would run, so the 2x results are a best case for oversampling.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include "jim/dsp/osc_blep.h"
#include "jim/dsp/osc_sine.h"
#include "wav.h"

#define FRAMES (44100u * 2u)
#define TAPS 127

static double taps[TAPS];

static double bessel_i0(double x)
{
    double sum = 1.0, term = 1.0;
    for (int k = 1; k < 40; k++) {
        term *= (x / (2.0 * k)) * (x / (2.0 * k));
        sum += term;
    }
    return sum;
}

static void design_halfband(void)
{
    const double beta = 10.0, pi = 3.14159265358979323846;
    double sum = 0.0;
    for (int i = 0; i < TAPS; i++) {
        double m = i - (TAPS - 1) / 2.0;
        double sinc = m == 0.0 ? 0.5 : sin(pi * 0.5 * m) / (pi * m);
        double r = 2.0 * i / (TAPS - 1) - 1.0;
        taps[i] = sinc * bessel_i0(beta * sqrt(1.0 - r * r)) / bessel_i0(beta);
        sum += taps[i];
    }
    for (int i = 0; i < TAPS; i++) {
        taps[i] /= sum;
    }
}

/*
 * 4-point polyBLEP. The band-limited step is the integral H of the cubic
 * B-spline (support 4 samples); the correction is H minus the ideal step,
 * scaled by the saw's step of -2. With u = |t| the distance in samples:
 *   H(-u) = (2 - u)^4 / 24                                  1 <= u < 2
 *   H(-u) = 1/24 + 2.75/6 + (-4u + 2u^3 - 0.75u^4) / 6       0 <= u < 1
 * and the correction is +2 H(-u) after the step, -2 H(-u) before it.
 * (The same construction with the linear B-spline gives (1 - u)^2: the
 * 2-point form in jim/dsp/osc_blep.h.)
 */
static double blep4_correction(double t)
{
    double u = t < 0 ? -t : t;
    if (u >= 2.0) {
        return 0.0;
    }
    double h = u >= 1.0 ? (2.0 - u) * (2.0 - u) * (2.0 - u) * (2.0 - u) / 24.0
                        : 1.0 / 24.0 + 2.75 / 6.0 + (-4.0 * u + 2.0 * u * u * u - 0.75 * u * u * u * u) / 6.0;
    return t >= 0 ? 2.0 * h : -2.0 * h;
}

static q31 saw(int blep, jim_phase phase, uint32_t increment, jim_blep_norm norm)
{
    if (blep == 2) {
        double naive = (double)(int32_t)(phase ^ 0x80000000u) / 2147483648.0;
        double t = (double)(int32_t)phase / (double)increment;
        double out = naive + blep4_correction(t);
        return (q31)(out * 2147483647.0);
    }
    if (blep == 3) {
        return jim_blep4_saw(phase, increment, norm);
    }
    return blep ? jim_blep_saw(phase, increment, norm) : (q31)(phase ^ 0x80000000u);
}

static int write(const char *path, int blep, int oversample, uint8_t note)
{
    jim_wav *wav = jim_wav_open(path, 44100u);
    if (!wav) {
        perror(path);
        return 1;
    }
    uint32_t increment = jim_note_to_increment(note) / (uint32_t)oversample;
    jim_blep_norm norm = jim_blep_norm_for(increment);
    jim_phase phase = 0;
    double history[TAPS] = { 0 };
    for (uint32_t done = 0; done < FRAMES; done++) {
        q31 out;
        if (oversample == 1) {
            out = saw(blep, phase, increment, norm) >> 2; /* -12 dBFS */
            phase += increment;
        } else {
            for (int k = 0; k < 2; k++) {
                for (int i = TAPS - 1; i > 0; i--) {
                    history[i] = history[i - 1];
                }
                history[0] = (double)saw(blep, phase, increment, norm) / 4.0;
                phase += increment;
            }
            double acc = 0.0;
            for (int i = 0; i < TAPS; i++) {
                acc += taps[i] * history[i];
            }
            out = (q31)acc;
        }
        jim_wav_write(wav, &out, &out, 1);
    }
    return jim_wav_close(wav);
}

int main(int argc, char **argv)
{
    if (argc != 3) {
        fprintf(stderr, "usage: jimos-osc-probe <midi-note> <out-prefix>\n");
        return 2;
    }
    design_halfband();
    uint8_t note = (uint8_t)atoi(argv[1]);
    static const struct { const char *suffix; int blep, oversample; } kinds[] = {
        { "naive", 0, 1 }, { "blep", 1, 1 }, { "naive2x", 0, 2 }, { "blep2x", 1, 2 }, { "blep4", 2, 1 },
        { "blep4fx", 3, 1 },
    };
    int failed = 0;
    for (unsigned i = 0; i < sizeof kinds / sizeof kinds[0]; i++) {
        char path[512];
        snprintf(path, sizeof path, "%s-%s.wav", argv[2], kinds[i].suffix);
        failed |= write(path, kinds[i].blep, kinds[i].oversample, note);
    }
    return failed;
}
