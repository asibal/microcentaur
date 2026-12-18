// dsp.h: state and entry points for the Micro Centaur circuit model.
// Includes portions derived from ChowCentaur, Copyright (c) 2020,
// jatinchowdhury18, licensed under the BSD 3-Clause License (see
// LICENSE-ChowCentaur).
#ifndef DSP_H
#define DSP_H

#include <stdint.h>

#include "params.h"

// ---- Small wave-digital-filter building blocks ---------------------------
// These are plain state/coefficient records (no virtual calls, no heap), so
// the whole effect lives in the host-owned State block.
struct WCap {
    float R, G;      // port resistance / conductance
    float a, b, z;   // incident, reflected, stored incident (one-sample delay)
};

struct WRes {
    float R, G;
    float a, b;
};

struct WRvs {
    float R, G;
    float Vs;
    float a, b;
};

struct WPar {
    float R, G;
    float r1, r2;    // port reflection factors
    float bDiff, bTemp;
    float a, b;
};

struct WSer {
    float R, G;
    float r1, r2;
    float a, b;
};

struct WPol {
    float R, G;
    float a, b;
};

// ---- Second-order / first-order IIR filters (transposed direct form II) ---
struct IIR1 {
    float b0, b1, a1;
    float z1;
};

struct IIR2 {
    float b0, b1, b2, a1, a2;
    float z1, z2;
};

// ---- Parameter smoothers --------------------------------------------------
// Linear and multiplicative ramps matching the original 50 ms controls.
struct SmoothLin {
    float current, target, step;
    int countdown;
};

struct SmoothMul {
    float current, target, step;
    int countdown;
};

// ---- Fixed WDF trees ------------------------------------------------------
struct PreAmpWdf {
    WCap C3, C5, C16;
    WRes R6, R7;
    WRvs Vbias2, Vbias;
    WPar P1, P2, P3;
    WSer S1, S2, S3;
    WPol I1;
    float Vin_a, Vin_b, Vin_Vs;
};

struct ClipWdf {
    WCap C9, C10;
    WRes R13;
    WRvs Vin, Vbias;
    WPol I1;
    WSer S1, S2, S3;
    WPar P1;
    float D_a, D_b;               // diode-pair wave state
    float D_Is, D_Vt, D_oneOverVt;
    float D_R_Is, D_R_Is_over_Vt, D_logR_Is_over_Vt;
};

struct Ff2Wdf {
    WCap C4, C6, C11, C12;
    WRes R5, R8, R9, R15, R16, R17, R18, RVTop, RVBot;
    WRvs Vbias;
    WSer S1, S2, S3, S4, S5, S6, S7;
    WPar P1, P2, P3, P4, P5, P6;
    WPol I1;
    float Vin_a, Vin_b, Vin_Vs;
};

struct Polyphase2x {
    float up_state[7];
    float down_state[6];
    float down_delay;
};

struct Dsp {
    float fs;
    int ramp_samples;
    float tone_K;

    IIR1 input_buf;
    PreAmpWdf pre;
    IIR2 amp;
    ClipWdf clip;
    Polyphase2x os;
    Ff2Wdf ff2;
    IIR1 summing;
    IIR1 tone;
    IIR1 out_stage;
    IIR2 dc_block;

    SmoothMul amp_r10b;
    SmoothLin treble_smooth;
    SmoothMul level_smooth;
};

void dsp_init(Dsp &d, float sample_rate);
void dsp_reset(Dsp &d);
void dsp_param(Dsp &d, uint32_t index, float value);
void dsp_process(Dsp &d, const float *in, float *out, uint32_t frames);

#endif
