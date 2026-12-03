/*
 * James DSP FHT (Fast Hartley Transform) codelet backend implementation.
 * Derived from James DSP Effects/eel2/numericSys/codelet.c (GPL v2 or later), rewritten for this project: generic FHT, not the original unrolled kernels.
 * Computes the unnormalized Discrete Hartley Transform:
 *   H[k] = sum_{n=0}^{N-1} x[n] * (cos(2*pi*k*n/N) + sin(2*pi*k*n/N))
 * on an array x[0..N-1] already permuted in bit-reversed order via bit[j].
 */
#include "codelet.h"
#include <math.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

void fhtbitReversalTbl(unsigned *dst, unsigned int n)
{
    if (!dst || n == 0) return;
    unsigned int bits = 0;
    for (unsigned int t = n; t > 1; t >>= 1) {
        ++bits;
    }
    for (unsigned int i = 0; i < n; ++i) {
        unsigned int v = i;
        unsigned int r = 0;
        for (unsigned int b = 0; b < bits; ++b) {
            r = (r << 1) | (v & 1u);
            v >>= 1;
        }
        dst[i] = r;
    }
}

void fhtsinHalfTblFloat(float *dst, unsigned int n)
{
    if (!dst || n == 0) return;
    const double twoPiOverN = (2.0 * M_PI) / (double)n;
    for (unsigned int i = 0; i < n; ++i) {
        dst[i] = (float)sin(twoPiOverN * (double)i);
    }
}

static inline void fht_core(float *x, const float *sinTab, unsigned int n)
{
    /* Stage 1: size 2 butterflies */
    for (unsigned int i = 0; i < n; i += 2) {
        const float a = x[i];
        const float b = x[i + 1];
        x[i]     = a + b;
        x[i + 1] = a - b;
    }
    if (n == 2) return;

    /* Stage 2: size 4 butterflies */
    for (unsigned int i = 0; i < n; i += 4) {
        const float e0 = x[i];
        const float e1 = x[i + 1];
        const float o0 = x[i + 2];
        const float o1 = x[i + 3];
        x[i]     = e0 + o0;
        x[i + 1] = e1 + o1;
        x[i + 2] = e0 - o0;
        x[i + 3] = e1 - o1;
    }
    if (n == 4) return;

    /* Stages 3..log2(N): radix-2 decimation-in-time FHT */
    const unsigned int quarterN = n >> 2;
    for (unsigned int half = 4; half < n; half <<= 1) {
        const unsigned int span = half << 1;
        const unsigned int halfOver2 = half >> 1;
        const unsigned int tabStep = n / span;

        for (unsigned int base = 0; base < n; base += span) {
            float *E = x + base;
            float *O = E + half;

            /* k = 0: cos = 1, sin = 0 */
            {
                const float e = E[0];
                const float o = O[0];
                E[0] = e + o;
                O[0] = e - o;
            }
            /* k = half / 2: cos = 0, sin = 1 */
            {
                const float e = E[halfOver2];
                const float o = O[halfOver2];
                E[halfOver2] = e + o;
                O[halfOver2] = e - o;
            }

            /* 1 <= k < half / 2 paired with k' = half - k */
            unsigned int tabIdx = tabStep;
            for (unsigned int k = 1; k < halfOver2; ++k, tabIdx += tabStep) {
                const unsigned int kp = half - k;
                const float s = sinTab[tabIdx];
                const float c = sinTab[tabIdx + quarterN];

                const float ok  = O[k];
                const float okp = O[kp];

                const float t1 = c * ok + s * okp;
                const float t2 = s * ok - c * okp;

                const float ek  = E[k];
                const float ekp = E[kp];

                E[k]  = ek + t1;
                O[k]  = ek - t1;
                E[kp] = ekp + t2;
                O[kp] = ekp - t2;
            }
        }
    }
}

void DFT2(float *x, const float *sinTab)       { (void)sinTab; const float a = x[0], b = x[1]; x[0] = a + b; x[1] = a - b; }
void DFT4(float *x, const float *sinTab)       { fht_core(x, sinTab, 4u); }
void DFT8(float *x, const float *sinTab)       { fht_core(x, sinTab, 8u); }
void DFT16(float *x, const float *sinTab)      { fht_core(x, sinTab, 16u); }
void DFT32(float *x, const float *sinTab)      { fht_core(x, sinTab, 32u); }
void DFT64(float *x, const float *sinTab)      { fht_core(x, sinTab, 64u); }
void DFT128(float *x, const float *sinTab)     { fht_core(x, sinTab, 128u); }
void DFT256(float *x, const float *sinTab)     { fht_core(x, sinTab, 256u); }
void DFT512(float *x, const float *sinTab)     { fht_core(x, sinTab, 512u); }
void DFT1024(float *x, const float *sinTab)    { fht_core(x, sinTab, 1024u); }
void DFT2048(float *x, const float *sinTab)    { fht_core(x, sinTab, 2048u); }
void DFT4096(float *x, const float *sinTab)    { fht_core(x, sinTab, 4096u); }
void DFT8192(float *x, const float *sinTab)    { fht_core(x, sinTab, 8192u); }
void DFT16384(float *x, const float *sinTab)   { fht_core(x, sinTab, 16384u); }
void DFT32768(float *x, const float *sinTab)   { fht_core(x, sinTab, 32768u); }
void DFT65536(float *x, const float *sinTab)   { fht_core(x, sinTab, 65536u); }
void DFT131072(float *x, const float *sinTab)  { fht_core(x, sinTab, 131072u); }
void DFT262144(float *x, const float *sinTab)  { fht_core(x, sinTab, 262144u); }
void DFT524288(float *x, const float *sinTab)  { fht_core(x, sinTab, 524288u); }
void DFT1048576(float *x, const float *sinTab) { fht_core(x, sinTab, 1048576u); }
