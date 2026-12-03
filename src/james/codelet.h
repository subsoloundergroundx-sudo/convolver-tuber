/*
 * James DSP FHT (Fast Hartley Transform) codelet backend header.
 * Derived from James DSP Effects/eel2/numericSys/codelet.h (GPL v2 or later), rewritten for this project: generic FHT, not the original unrolled kernels.
 * Provides bit-reversal, half-sine lookup table, and power-of-two FHT kernels
 * required by Effects/eel2/numericSys/FFTConvolver.c.
 */
#ifndef _JAMESDSP_CODELET_H
#define _JAMESDSP_CODELET_H

#ifdef __cplusplus
extern "C" {
#endif

void fhtbitReversalTbl(unsigned *dst, unsigned int n);
void fhtsinHalfTblFloat(float *dst, unsigned int n);

void DFT2(float *x, const float *sinTab);
void DFT4(float *x, const float *sinTab);
void DFT8(float *x, const float *sinTab);
void DFT16(float *x, const float *sinTab);
void DFT32(float *x, const float *sinTab);
void DFT64(float *x, const float *sinTab);
void DFT128(float *x, const float *sinTab);
void DFT256(float *x, const float *sinTab);
void DFT512(float *x, const float *sinTab);
void DFT1024(float *x, const float *sinTab);
void DFT2048(float *x, const float *sinTab);
void DFT4096(float *x, const float *sinTab);
void DFT8192(float *x, const float *sinTab);
void DFT16384(float *x, const float *sinTab);
void DFT32768(float *x, const float *sinTab);
void DFT65536(float *x, const float *sinTab);
void DFT131072(float *x, const float *sinTab);
void DFT262144(float *x, const float *sinTab);
void DFT524288(float *x, const float *sinTab);
void DFT1048576(float *x, const float *sinTab);

#ifdef __cplusplus
}
#endif

#endif /* _JAMESDSP_CODELET_H */
