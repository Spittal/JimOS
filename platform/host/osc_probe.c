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

static q31 saw(int blep, jim_phase phase, uint32_t increment, jim_blep_norm norm)
{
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
        { "naive", 0, 1 }, { "blep", 1, 1 }, { "naive2x", 0, 2 }, { "blep2x", 1, 2 },
    };
    int failed = 0;
    for (unsigned i = 0; i < sizeof kinds / sizeof kinds[0]; i++) {
        char path[512];
        snprintf(path, sizeof path, "%s-%s.wav", argv[2], kinds[i].suffix);
        failed |= write(path, kinds[i].blep, kinds[i].oversample, note);
    }
    return failed;
}
