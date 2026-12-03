/*
 * Original James DSP source (GPL v2 or later):
 *   Effects/vacuumTube.c
 * Self-contained port for Render DSP Pro audio thread (no JamesDSPLib or EEL dependencies):
 *   - Sample-rate adaptive 2x..5x oversampling (anti-aliased 4th-order Butterworth LPFs)
 *   - 6-band Linkwitz-Riley crossover at exact James DSP frequencies (300, 950, 2200, 4000, 6000 Hz)
 *   - Odd-band inversion + even-harmonic squared subband warmth ("gordura") + triode saturation
 *   - Gain-compensated pregain (-3..+12 dB) / postgain + 5 Hz DC blocker
 */
#include "JamesVacuumTube.h"
#include <math.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

static inline float jvt_db2magf(double dB)
{
    return (float)pow(10.0, dB * 0.05);
}

static inline double jvt_clamp(double v, double lo, double hi)
{
    return (v < lo) ? lo : ((v > hi) ? hi : v);
}

static void jvt_biquad_reset(JvtBiquad *b)
{
    b->z1 = 0.0;
    b->z2 = 0.0;
}

static void jvt_biquad_butter_lp(JvtBiquad *b, double fc, double fs, double q)
{
    if (fc < 5.0) fc = 5.0;
    if (fc > 0.46 * fs) fc = 0.46 * fs;
    double k = tan(M_PI * fc / fs);
    double k2 = k * k;
    double invQ = 1.0 / q;
    double norm = 1.0 / (1.0 + k * invQ + k2);
    b->b0 = k2 * norm;
    b->b1 = 2.0 * b->b0;
    b->b2 = b->b0;
    b->a1 = 2.0 * (k2 - 1.0) * norm;
    b->a2 = (1.0 - k * invQ + k2) * norm;
    jvt_biquad_reset(b);
}

static void jvt_biquad_lr2_pair(JvtBiquad *lp, JvtBiquad *hp, double fc, double fs)
{
    if (fc < 5.0) fc = 5.0;
    if (fc > 0.46 * fs) fc = 0.46 * fs;
    double k = tan(M_PI * fc / fs);
    double k2 = k * k;
    /* Linkwitz-Riley 2nd order: Q = 0.5 -> 1/Q = 2.0 */
    double norm = 1.0 / (1.0 + 2.0 * k + k2);
    double a1 = 2.0 * (k2 - 1.0) * norm;
    double a2 = (1.0 - 2.0 * k + k2) * norm;

    lp->b0 = k2 * norm;
    lp->b1 = 2.0 * lp->b0;
    lp->b2 = lp->b0;
    lp->a1 = a1;
    lp->a2 = a2;
    jvt_biquad_reset(lp);

    hp->b0 = norm;
    hp->b1 = -2.0 * norm;
    hp->b2 = norm;
    hp->a1 = a1;
    hp->a2 = a2;
    jvt_biquad_reset(hp);
}

static inline double jvt_biquad_step(JvtBiquad *b, double x)
{
    double y = b->b0 * x + b->z1;
    b->z1 = b->b1 * x - b->a1 * y + b->z2;
    b->z2 = b->b2 * x - b->a2 * y;
    return y;
}

static void jvt_allpass1_init(JvtAllpass1 *ap, double fc, double fs)
{
    if (fc < 5.0) fc = 5.0;
    if (fc > 0.46 * fs) fc = 0.46 * fs;
    double k = tan(M_PI * fc / fs);
    ap->a = (k - 1.0) / (k + 1.0);
    ap->x1 = 0.0;
    ap->y1 = 0.0;
}

static inline double jvt_allpass1_step(JvtAllpass1 *ap, double x)
{
    double y = ap->a * x + ap->x1 - ap->a * ap->y1;
    ap->x1 = x;
    ap->y1 = y;
    return y;
}

static void jvt_oversampler_init(JvtOversampler *s, int factor, double baseFs)
{
    s->factor = factor;
    double osFs = baseFs * (double)factor;
    double fc = 0.43 * baseFs;
    /* 4th-order Butterworth cascade: Q1 = 0.54119610, Q2 = 1.30656296 */
    jvt_biquad_butter_lp(&s->up1, fc, osFs, 0.54119610);
    jvt_biquad_butter_lp(&s->up2, fc, osFs, 1.30656296);
    jvt_biquad_butter_lp(&s->down1, fc, osFs, 0.54119610);
    jvt_biquad_butter_lp(&s->down2, fc, osFs, 1.30656296);
}

static void jvt_oversampler_reset(JvtOversampler *s)
{
    jvt_biquad_reset(&s->up1);
    jvt_biquad_reset(&s->up2);
    jvt_biquad_reset(&s->down1);
    jvt_biquad_reset(&s->down2);
}

static inline void jvt_oversample_stepup(JvtOversampler *s, float inSample, double outBuf[5])
{
    const double zeroStuffGain = (double)s->factor;
    for (int j = 0; j < s->factor; ++j) {
        double x = (j == 0) ? ((double)inSample * zeroStuffGain) : 0.0;
        x = jvt_biquad_step(&s->up1, x);
        outBuf[j] = jvt_biquad_step(&s->up2, x);
    }
}

static inline float jvt_oversample_stepdown(JvtOversampler *s, const double inBuf[5])
{
    double firstDecim = 0.0;
    for (int j = 0; j < s->factor; ++j) {
        double x = jvt_biquad_step(&s->down1, inBuf[j]);
        x = jvt_biquad_step(&s->down2, x);
        if (j == 0) {
            firstDecim = x;
        }
    }
    return (float)firstDecim;
}

static void jvt_init_6bands(JvtSixBandsCrossover *c, double fs, double f0, double f1, double f2, double f3, double f4)
{
    const double freqs[5] = { f0, f1, f2, f3, f4 };
    memset(c, 0, sizeof(*c));
    for (int i = 0; i < 5; ++i) {
        jvt_biquad_lr2_pair(&c->lp[i], &c->hp[i], freqs[i], fs);
    }
    /* Match all-pass delay of cascaded upper splits on each lower band */
    for (int band = 0; band < 4; ++band) {
        int cnt = 0;
        for (int split = band + 1; split < 5; ++split) {
            jvt_allpass1_init(&c->ap[band][cnt++], freqs[split], fs);
        }
        c->apCount[band] = cnt;
    }
    c->apCount[4] = 0;
}

static void jvt_reset_6bands(JvtSixBandsCrossover *c)
{
    for (int i = 0; i < 5; ++i) {
        jvt_biquad_reset(&c->lp[i]);
        jvt_biquad_reset(&c->hp[i]);
        for (int k = 0; k < 5; ++k) {
            c->ap[i][k].x1 = 0.0;
            c->ap[i][k].y1 = 0.0;
        }
    }
}

static inline void jvt_process_6bands(JvtSixBandsCrossover *c, double x, double out[6])
{
    double rem = x;
    for (int i = 0; i < 5; ++i) {
        double low = jvt_biquad_step(&c->lp[i], rem);
        rem = jvt_biquad_step(&c->hp[i], rem);
        if (i < 4) {
            for (int k = 0; k < c->apCount[i]; ++k) {
                low = jvt_allpass1_step(&c->ap[i][k], low);
            }
        }
        out[i] = low;
    }
    out[5] = rem;
}

static void jvt_dc_init(JvtDcBlocker *dc, double fs)
{
    double fc = 5.0;
    double w = 2.0 * M_PI * fc / (fs > 100.0 ? fs : 48000.0);
    dc->coeff = jvt_clamp(1.0 - w, 0.90, 0.9999);
    dc->x1 = 0.0;
    dc->y1 = 0.0;
}

static inline double jvt_dc_step(JvtDcBlocker *dc, double x)
{
    double y = x - dc->x1 + dc->coeff * dc->y1;
    dc->x1 = x;
    dc->y1 = y;
    return y;
}

void JamesVTInit(JamesVacuumTube *tb, double fs)
{
    if (!tb) return;
    if (fs < 8000.0) fs = 48000.0;
    memset(tb, 0, sizeof(*tb));
    tb->fs = fs;
    tb->pregain = 1.0f;
    tb->postgain = 1.0f;
    tb->fatness = 0.40f;
    tb->targetPregain = 1.0f;
    tb->targetPostgain = 1.0f;
    tb->targetFatness = 0.40f;
    tb->needOversample = 0;

    int factor = 1;
    if (fs >= 30000.0 && fs < 65000.0) {
        factor = 2;
        tb->needOversample = 1;
    } else if (fs >= 20000.0 && fs < 30000.0) {
        factor = 3;
        tb->needOversample = 1;
    } else if (fs >= 14000.0 && fs < 20000.0) {
        factor = 4;
        tb->needOversample = 1;
    } else if (fs < 14000.0) {
        factor = 5;
        tb->needOversample = 1;
    }

    jvt_oversampler_init(&tb->smp[0], factor, fs);
    jvt_oversampler_init(&tb->smp[1], factor, fs);

    double procFs = tb->needOversample ? (fs * (double)factor) : fs;
    jvt_init_6bands(&tb->subband[0], procFs, 300.0, 950.0, 2200.0, 4000.0, 6000.0);
    jvt_init_6bands(&tb->subband[1], procFs, 300.0, 950.0, 2200.0, 4000.0, 6000.0);
    jvt_dc_init(&tb->dc[0], fs);
    jvt_dc_init(&tb->dc[1], fs);
}

void JamesVTReset(JamesVacuumTube *tb)
{
    if (!tb) return;
    jvt_oversampler_reset(&tb->smp[0]);
    jvt_oversampler_reset(&tb->smp[1]);
    jvt_reset_6bands(&tb->subband[0]);
    jvt_reset_6bands(&tb->subband[1]);
    tb->dc[0].x1 = 0.0; tb->dc[0].y1 = 0.0;
    tb->dc[1].x1 = 0.0; tb->dc[1].y1 = 0.0;
    tb->pregain = tb->targetPregain;
    tb->postgain = tb->targetPostgain;
    tb->fatness = tb->targetFatness;
}

void JamesVTSetGain(JamesVacuumTube *tb, double dbGain)
{
    if (!tb) return;
    if (dbGain > 12.0) dbGain = 12.0;
    if (dbGain < -3.0) dbGain = -3.0;
    float pg = jvt_db2magf(dbGain);
    tb->targetPregain = pg;
    tb->targetPostgain = 1.0f / pg;
}

void JamesVTSetFatness(JamesVacuumTube *tb, float fatness)
{
    if (!tb) return;
    if (fatness < 0.0f) fatness = 0.0f;
    if (fatness > 1.0f) fatness = 1.0f;
    tb->targetFatness = fatness;
}

static inline double jvt_tube_core(const double bandsIn[6], double harmScale, double driveAmount)
{
    double b0 = bandsIn[0];
    double b1 = -bandsIn[1];
    double b2 = bandsIn[2];
    double b3 = -bandsIn[3];
    double b4 = bandsIn[4];
    double b5 = -bandsIn[5];

    double allpass = b1 + b2 + b3 + b4;
    double h2 = b1 * b1;
    double h3 = b2 * b2;
    double h4 = b3 * b3;
    double h5 = b4 * b4;
    double evenHarm = (h2 + h3 + h4 + h5) * harmScale;
    double sum = b0 + evenHarm + allpass + b5;

    if (driveAmount > 1e-4) {
        /* Warm triode soft saturation preserving low-level linearity while compressing hot transients */
        double s = sum * (1.0 + 0.55 * driveAmount);
        sum = tanh(s) / (1.0 + 0.55 * driveAmount);
    }
    return sum;
}

void JamesVTProcess(JamesVacuumTube *tb, const float *inL, const float *inR, float *outL, float *outR, size_t n)
{
    if (!tb || !inL || !inR || !outL || !outR || n == 0) return;

    double up[2][5];
    double bandCh1[6], bandCh2[6];
    const double smoothCoeff = 1.0 - exp(-1.0 / (0.008 * (tb->fs > 100.0 ? tb->fs : 48000.0)));

    if (tb->needOversample) {
        const int factor = tb->smp[0].factor;
        for (size_t i = 0; i < n; ++i) {
            tb->pregain += (float)(smoothCoeff * ((double)tb->targetPregain - (double)tb->pregain));
            tb->postgain += (float)(smoothCoeff * ((double)tb->targetPostgain - (double)tb->postgain));
            tb->fatness += (float)(smoothCoeff * ((double)tb->targetFatness - (double)tb->fatness));

            /* Default fatness=0.40 -> harmScale = 0.2 * (0.35 + 1.65*0.40) = 0.202 (matches James DSP 0.2) */
            const double harmScale = 0.20 * (0.35 + 1.65 * (double)tb->fatness);
            const double driveNorm = jvt_clamp(((double)tb->pregain - 0.70) / 3.30, 0.0, 1.0) * (0.35 + 0.65 * (double)tb->fatness);

            jvt_oversample_stepup(&tb->smp[0], inL[i] * tb->pregain, up[0]);
            jvt_oversample_stepup(&tb->smp[1], inR[i] * tb->pregain, up[1]);
            for (int j = 0; j < factor; ++j) {
                jvt_process_6bands(&tb->subband[0], up[0][j], bandCh1);
                jvt_process_6bands(&tb->subband[1], up[1][j], bandCh2);
                up[0][j] = jvt_tube_core(bandCh1, harmScale, driveNorm);
                up[1][j] = jvt_tube_core(bandCh2, harmScale, driveNorm);
            }
            double yL = jvt_dc_step(&tb->dc[0], (double)jvt_oversample_stepdown(&tb->smp[0], up[0]));
            double yR = jvt_dc_step(&tb->dc[1], (double)jvt_oversample_stepdown(&tb->smp[1], up[1]));
            outL[i] = (float)(yL * (double)tb->postgain);
            outR[i] = (float)(yR * (double)tb->postgain);
        }
    } else {
        for (size_t i = 0; i < n; ++i) {
            tb->pregain += (float)(smoothCoeff * ((double)tb->targetPregain - (double)tb->pregain));
            tb->postgain += (float)(smoothCoeff * ((double)tb->targetPostgain - (double)tb->postgain));
            tb->fatness += (float)(smoothCoeff * ((double)tb->targetFatness - (double)tb->fatness));

            const double harmScale = 0.25 * (0.35 + 1.65 * (double)tb->fatness);
            const double driveNorm = jvt_clamp(((double)tb->pregain - 0.70) / 3.30, 0.0, 1.0) * (0.35 + 0.65 * (double)tb->fatness);

            jvt_process_6bands(&tb->subband[0], (double)inL[i] * (double)tb->pregain, bandCh1);
            jvt_process_6bands(&tb->subband[1], (double)inR[i] * (double)tb->pregain, bandCh2);
            double yL = jvt_dc_step(&tb->dc[0], jvt_tube_core(bandCh1, harmScale, driveNorm));
            double yR = jvt_dc_step(&tb->dc[1], jvt_tube_core(bandCh2, harmScale, driveNorm));
            outL[i] = (float)(yL * (double)tb->postgain);
            outR[i] = (float)(yR * (double)tb->postgain);
        }
    }
}
