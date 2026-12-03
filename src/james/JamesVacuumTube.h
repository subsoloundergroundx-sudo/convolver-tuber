/*
 * Original James DSP source (GPL v2 or later):
 *   Effects/vacuumTube.c
 * Self-contained Vacuum Tube harmonic post-stage for Render DSP Pro.
 */
#ifndef JAMES_VACUUM_TUBE_H
#define JAMES_VACUUM_TUBE_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    double b0, b1, b2, a1, a2;
    double z1, z2;
} JvtBiquad;

typedef struct {
    double a;
    double x1, y1;
} JvtAllpass1;

typedef struct {
    int factor;
    JvtBiquad up1;
    JvtBiquad up2;
    JvtBiquad down1;
    JvtBiquad down2;
} JvtOversampler;

typedef struct {
    /* 5 Linkwitz-Riley 2nd-order crossover splitters: 300, 950, 2200, 4000, 6000 Hz */
    JvtBiquad lp[5];
    JvtBiquad hp[5];
    /* Phase-alignment 1st-order allpasses so all 6 bands sum with flat 0 dB magnitude */
    JvtAllpass1 ap[5][5];
    int apCount[5];
} JvtSixBandsCrossover;

typedef struct {
    double x1, y1, coeff;
} JvtDcBlocker;

typedef struct {
    int needOversample;
    double fs;
    JvtOversampler smp[2];
    JvtSixBandsCrossover subband[2];
    JvtDcBlocker dc[2];
    float pregain;
    float postgain;
    float fatness;
    float targetPregain;
    float targetPostgain;
    float targetFatness;
} JamesVacuumTube;

void JamesVTInit(JamesVacuumTube *tb, double fs);
void JamesVTReset(JamesVacuumTube *tb);
void JamesVTSetGain(JamesVacuumTube *tb, double dbGain);
void JamesVTSetFatness(JamesVacuumTube *tb, float fatness);
void JamesVTProcess(JamesVacuumTube *tb, const float *inL, const float *inR, float *outL, float *outR, size_t n);

#ifdef __cplusplus
}
#endif

#endif /* JAMES_VACUUM_TUBE_H */
