// dsp.cpp: Micro Centaur — Klon Centaur / ChowCentaur circuit model (mono, 44.1/48 kHz).
//
// Portions derived from ChowCentaur (https://github.com/jatinchowdhury18/KlonCentaur):
// Copyright (c) 2020, jatinchowdhury18. All rights reserved.
// Licensed under the BSD 3-Clause License; see LICENSE-ChowCentaur and
// THIRD_PARTY_NOTICES.md.
//
// Port of the "Traditional" mode of ChowCentaur 1.4.0:
//   input buffer -> pre-amp WDF + FF1 -> amplifier stage -> 2x oversampled
//   diode clipping WDF -> FF2 side-chain WDF -> summing amp -> tone stack
//   -> inverting/clipping stage -> output level stage -> 35 Hz DC blocker.
//
// Everything is float, fixed-size and heap-free. Coefficients are prepared in
// dsp_init()/dsp_param(); process() only evaluates fixed polynomial/filter
// recurrences. The parameter controls are GAIN, TREBLE and LEVEL (0..100%).
#include "dsp.h"

#include <resona/math.h>

namespace {

// ---------------------------------------------------------------------------
// Small helpers
// ---------------------------------------------------------------------------
inline float clampf(float x, float lo, float hi)
{
    return x < lo ? lo : (x > hi ? hi : x);
}

inline void flush_tiny(float &x)
{
    if (x < 1.0e-20f && x > -1.0e-20f) {
        x = 0.0f;
    }
}

// ---------------------------------------------------------------------------
// Wright omega approximation (Stefano D'Angelo / ChowDSP), plus a degree-9
// polynomial around zero replacing the original large lookup table.
// ---------------------------------------------------------------------------
inline float log2_poly(float x)
{
    return -2.213475204444817f +
           x * (3.148297929334117f +
                x * (-1.098865286222744f + x * 0.1640425613334452f));
}

// ChowCentaur's diode model evaluates Omega::omega4 with double precision.
// Its double log_approx() specialization computes the exponent with
// `(exponent_bits >> 53) - 510`; emulating that here keeps the upper-range
// diode curve identical to the original plugin (it only runs for x >= 8).
inline float log_approx(float x)
{
    union {
        uint32_t u;
        float f;
    } v;
    v.f = x;
    int32_t ex = (int32_t)(v.u & 0x7f800000u);
    int32_t E = (ex >> 23) - 127;
    int32_t e = ((E + 1023) >> 1) - 510;
    v.u = (v.u - (uint32_t)ex) | 0x3f800000u;
    return 0.693147180559945f * ((float)e + log2_poly(v.f));
}

inline float pow2_poly(float x)
{
    return 1.0f + x * (0.6931471805599453f +
                       x * (0.2274112777602189f + x * 0.07944154167983575f));
}

inline float exp_approx(float x)
{
    x = 1.442695040888963f * x;
    if (x < -126.0f) {
        x = -126.0f;
    }
    union {
        int32_t i;
        float f;
    } v;
    int32_t xi = (int32_t)x;
    int32_t l = x < 0.0f ? xi - 1 : xi;
    float f = x - (float)l;
    v.i = (l + 127) << 23;
    return v.f * pow2_poly(f);
}

inline float omega4(float x)
{
    const float x1 = -3.341459552768620f;
    const float x2 = 8.0f;
    const float a = -1.314293149877800e-3f;
    const float b = 4.775931364975583e-2f;
    const float c = 3.631952663804445e-1f;
    const float d = 6.313183464296682e-1f;

    float y;
    if (x < x1) {
        y = 0.0f;
    } else if (x < x2) {
        y = d + x * (c + x * (b + x * a));
    } else {
        y = x - log_approx(x);
    }
    return y - (y - exp_approx(x - y)) / (y + 1.0f);
}

// Wright omega W(e^x), accurate to ~1e-7 in float on [-0.5, 0.5].
inline float wright_omega(float x)
{
    if (x < -0.5f || x > 0.5f) {
        return omega4(x);
    }
    float p = 1.1411076504790371e-06f;
    p = p * x - 1.2889397849440809e-07f;
    p = p * x - 1.8935155717585450e-05f;
    p = p * x + 4.7445831847217435e-05f;
    p = p * x + 2.3214859005096355e-04f;
    p = p * x - 1.6360672601697095e-03f;
    p = p * x - 1.3428596031401345e-03f;
    p = p * x + 7.3677805243259453e-02f;
    p = p * x + 3.6189625663411079e-01f;
    p = p * x + 5.6714329040944422e-01f;
    return p;
}

// ---------------------------------------------------------------------------
// WDF leaf-node operations
// ---------------------------------------------------------------------------
inline void cap_init(WCap &c, float value, float fs)
{
    c.R = 1.0f / (2.0f * value * fs);
    c.G = 1.0f / c.R;
    c.a = c.b = c.z = 0.0f;
}

inline void cap_reset(WCap &c)
{
    c.a = c.b = c.z = 0.0f;
}

inline void cap_inc(WCap &c, float x)
{
    c.a = x;
    c.z = x;
    flush_tiny(c.z);
}

inline float cap_ref(WCap &c)
{
    c.b = c.z;
    return c.b;
}

inline void res_init(WRes &r, float value)
{
    r.R = value;
    r.G = 1.0f / value;
    r.a = r.b = 0.0f;
}

inline void res_reset(WRes &r)
{
    r.a = r.b = 0.0f;
}

inline void res_inc(WRes &r, float x)
{
    r.a = x;
}

inline float res_ref(WRes &r)
{
    r.b = 0.0f;
    return r.b;
}

inline void rvs_init(WRvs &v, float value)
{
    v.R = value;
    v.G = 1.0f / value;
    v.Vs = 0.0f;
    v.a = v.b = 0.0f;
}

inline void rvs_reset(WRvs &v)
{
    v.Vs = 0.0f;
    v.a = v.b = 0.0f;
}

inline void rvs_inc(WRvs &v, float x)
{
    v.a = x;
}

inline float rvs_ref(WRvs &v)
{
    v.b = v.Vs;
    return v.b;
}

inline void par_calc(WPar &p, float g1, float g2)
{
    p.G = g1 + g2;
    p.R = 1.0f / p.G;
    p.r1 = g1 / p.G;
    p.r2 = g2 / p.G;
}

inline void par_reset(WPar &p)
{
    p.bDiff = p.bTemp = 0.0f;
    p.a = p.b = 0.0f;
}

inline void ser_calc(WSer &s, float r1val, float r2val)
{
    s.R = r1val + r2val;
    s.G = 1.0f / s.R;
    s.r1 = r1val / s.R;
    s.r2 = r2val / s.R;
}

inline void ser_reset(WSer &s)
{
    s.a = s.b = 0.0f;
}

inline void pol_calc(WPol &p, float r)
{
    p.R = r;
    p.G = 1.0f / r;
}

inline void pol_reset(WPol &p)
{
    p.a = p.b = 0.0f;
}

// ---------------------------------------------------------------------------
// Pre-amp / FF1 WDF tree
//   P1=Par(C5,R6), S1=Ser(P1,Vbias), P2=Par(Vbias2,C16), S2=Ser(P2,R7),
//   P3=Par(S1,S2), S3=Ser(P3,C3), I1=Inv(S3), Vin=Ideal(I1)
// ---------------------------------------------------------------------------
inline float pre_p1_ref(PreAmpWdf &p)
{
    float r1 = cap_ref(p.C5);
    float r2 = res_ref(p.R6);
    p.P1.bDiff = r2 - r1;
    p.P1.bTemp = -p.P1.r1 * p.P1.bDiff;
    p.P1.b = r2 + p.P1.bTemp;
    return p.P1.b;
}

inline void pre_p1_inc(PreAmpWdf &p, float x)
{
    float b2 = x + p.P1.bTemp;
    cap_inc(p.C5, p.P1.bDiff + b2);
    res_inc(p.R6, b2);
    p.P1.a = x;
}

inline float pre_s1_ref(PreAmpWdf &p)
{
    float r1 = pre_p1_ref(p);
    float r2 = rvs_ref(p.Vbias);
    p.S1.b = -(r1 + r2);
    return p.S1.b;
}

inline void pre_s1_inc(PreAmpWdf &p, float x)
{
    float b1 = p.P1.b - p.S1.r1 * (x + p.P1.b + p.Vbias.b);
    pre_p1_inc(p, b1);
    rvs_inc(p.Vbias, -(x + b1));
    p.S1.a = x;
}

inline float pre_p2_ref(PreAmpWdf &p)
{
    float r1 = rvs_ref(p.Vbias2);
    float r2 = cap_ref(p.C16);
    p.P2.bDiff = r2 - r1;
    p.P2.bTemp = -p.P2.r1 * p.P2.bDiff;
    p.P2.b = r2 + p.P2.bTemp;
    return p.P2.b;
}

inline void pre_p2_inc(PreAmpWdf &p, float x)
{
    float b2 = x + p.P2.bTemp;
    rvs_inc(p.Vbias2, p.P2.bDiff + b2);
    cap_inc(p.C16, b2);
    p.P2.a = x;
}

inline float pre_s2_ref(PreAmpWdf &p)
{
    float r1 = pre_p2_ref(p);
    float r2 = res_ref(p.R7);
    p.S2.b = -(r1 + r2);
    return p.S2.b;
}

inline void pre_s2_inc(PreAmpWdf &p, float x)
{
    float b1 = p.P2.b - p.S2.r1 * (x + p.P2.b + p.R7.b);
    pre_p2_inc(p, b1);
    res_inc(p.R7, -(x + b1));
    p.S2.a = x;
}

inline float pre_p3_ref(PreAmpWdf &p)
{
    float r1 = pre_s1_ref(p);
    float r2 = pre_s2_ref(p);
    p.P3.bDiff = r2 - r1;
    p.P3.bTemp = -p.P3.r1 * p.P3.bDiff;
    p.P3.b = r2 + p.P3.bTemp;
    return p.P3.b;
}

inline void pre_p3_inc(PreAmpWdf &p, float x)
{
    float b2 = x + p.P3.bTemp;
    float b1 = p.P3.bDiff + b2;
    pre_s1_inc(p, b1);
    pre_s2_inc(p, b2);
    p.P3.a = x;
}

inline float pre_s3_ref(PreAmpWdf &p)
{
    float r1 = pre_p3_ref(p);
    float r2 = cap_ref(p.C3);
    p.S3.b = -(r1 + r2);
    return p.S3.b;
}

inline void pre_s3_inc(PreAmpWdf &p, float x)
{
    float b1 = p.P3.b - p.S3.r1 * (x + p.P3.b + p.C3.b);
    pre_p3_inc(p, b1);
    cap_inc(p.C3, -(x + b1));
    p.S3.a = x;
}

inline float pre_i1_ref(PreAmpWdf &p)
{
    p.I1.b = -pre_s3_ref(p);
    return p.I1.b;
}

inline void pre_i1_inc(PreAmpWdf &p, float x)
{
    p.I1.a = x;
    pre_s3_inc(p, -x);
}

inline void preamp_clear(PreAmpWdf &p)
{
    cap_reset(p.C3);
    cap_reset(p.C5);
    cap_reset(p.C16);
    res_reset(p.R6);
    res_reset(p.R7);
    rvs_reset(p.Vbias2);
    rvs_reset(p.Vbias);
    par_reset(p.P1);
    par_reset(p.P2);
    par_reset(p.P3);
    ser_reset(p.S1);
    ser_reset(p.S2);
    ser_reset(p.S3);
    pol_reset(p.I1);
    p.Vin_a = p.Vin_b = p.Vin_Vs = 0.0f;
}

inline void preamp_set_gain(Dsp &d, float gain)
{
    PreAmpWdf &p = d.pre;
    // The original allows the gain pot to reach 0 ohm exactly; the series
    // adaptor below uses only this resistor's R, not its conductance.
    float r = gain * 100000.0f;
    if (r < 0.0f) {
        r = 0.0f;
    }
    p.Vbias.R = r;
    p.Vbias.G = r > 0.0f ? 1.0f / r : 0.0f;
    ser_calc(p.S1, p.P1.R, p.Vbias.R);
    par_calc(p.P3, p.S1.G, p.S2.G);
    ser_calc(p.S3, p.P3.R, p.C3.R);
    pol_calc(p.I1, p.S3.R);
}

inline void preamp_init(Dsp &d)
{
    PreAmpWdf &p = d.pre;
    cap_init(p.C3, 0.1e-6f, d.fs);
    cap_init(p.C5, 68.0e-9f, d.fs);
    cap_init(p.C16, 1.0e-6f, d.fs);
    res_init(p.R6, 10000.0f);
    res_init(p.R7, 1500.0f);
    rvs_init(p.Vbias2, 15000.0f);
    rvs_init(p.Vbias, 50000.0f);

    par_calc(p.P1, p.C5.G, p.R6.G);
    ser_calc(p.S1, p.P1.R, p.Vbias.R);
    par_calc(p.P2, p.Vbias2.G, p.C16.G);
    ser_calc(p.S2, p.P2.R, p.R7.R);
    par_calc(p.P3, p.S1.G, p.S2.G);
    ser_calc(p.S3, p.P3.R, p.C3.R);
    pol_calc(p.I1, p.S3.R);
    preamp_clear(p);
}

inline void preamp_process(PreAmpWdf &p, float x, float &out, float &ff1)
{
    p.Vin_Vs = x;
    p.Vin_a = pre_i1_ref(p);
    out = 0.5f * (p.Vbias.a + p.Vbias.b) + 0.5f * (p.R6.a + p.R6.b);
    float vin_b = -p.Vin_a + 2.0f * p.Vin_Vs;
    p.Vin_b = vin_b;
    pre_i1_inc(p, vin_b);
    ff1 = 0.5f * p.Vbias2.G * (p.Vbias2.a - p.Vbias2.b);
}

// ---------------------------------------------------------------------------
// Clipping stage WDF tree (runs at 2x sample rate)
//   I1=Inv(Vin), S1=Ser(I1,C9), S2=Ser(S1,R13), S3=Ser(C10,Vbias),
//   P1=Par(S2,S3), D23=DiodePair(P1)
// ---------------------------------------------------------------------------
inline float clip_i1_ref(ClipWdf &c)
{
    float r = rvs_ref(c.Vin);
    c.I1.b = -r;
    return c.I1.b;
}

inline void clip_i1_inc(ClipWdf &c, float x)
{
    c.I1.a = x;
    rvs_inc(c.Vin, -x);
}

inline float clip_s1_ref(ClipWdf &c)
{
    float r1 = clip_i1_ref(c);
    float r2 = cap_ref(c.C9);
    c.S1.b = -(r1 + r2);
    return c.S1.b;
}

inline void clip_s1_inc(ClipWdf &c, float x)
{
    float b1 = c.I1.b - c.S1.r1 * (x + c.I1.b + c.C9.b);
    clip_i1_inc(c, b1);
    cap_inc(c.C9, -(x + b1));
    c.S1.a = x;
}

inline float clip_s2_ref(ClipWdf &c)
{
    float r1 = clip_s1_ref(c);
    float r2 = res_ref(c.R13);
    c.S2.b = -(r1 + r2);
    return c.S2.b;
}

inline void clip_s2_inc(ClipWdf &c, float x)
{
    float b1 = c.S1.b - c.S2.r1 * (x + c.S1.b + c.R13.b);
    clip_s1_inc(c, b1);
    res_inc(c.R13, -(x + b1));
    c.S2.a = x;
}

inline float clip_s3_ref(ClipWdf &c)
{
    float r1 = cap_ref(c.C10);
    float r2 = rvs_ref(c.Vbias);
    c.S3.b = -(r1 + r2);
    return c.S3.b;
}

inline void clip_s3_inc(ClipWdf &c, float x)
{
    float b1 = c.C10.b - c.S3.r1 * (x + c.C10.b + c.Vbias.b);
    cap_inc(c.C10, b1);
    rvs_inc(c.Vbias, -(x + b1));
    c.S3.a = x;
}

inline float clip_p1_ref(ClipWdf &c)
{
    float r1 = clip_s2_ref(c);
    float r2 = clip_s3_ref(c);
    c.P1.bDiff = r2 - r1;
    c.P1.bTemp = -c.P1.r1 * c.P1.bDiff;
    c.P1.b = r2 + c.P1.bTemp;
    return c.P1.b;
}

inline void clip_p1_inc(ClipWdf &c, float x)
{
    float b2 = x + c.P1.bTemp;
    float b1 = c.P1.bDiff + b2;
    clip_s2_inc(c, b1);
    clip_s3_inc(c, b2);
    c.P1.a = x;
}

inline float clip_diode_ref(ClipWdf &c)
{
    float a = c.D_a;
    float lambda = a > 0.0f ? 1.0f : (a < 0.0f ? -1.0f : 0.0f);
    float wright_in = c.D_logR_Is_over_Vt + lambda * a * c.D_oneOverVt +
                      c.D_R_Is_over_Vt;
    float w = wright_omega(wright_in);
    c.D_b = a + 2.0f * lambda * (c.D_R_Is - c.D_Vt * w);
    return c.D_b;
}

inline void clip_clear(ClipWdf &c)
{
    cap_reset(c.C9);
    cap_reset(c.C10);
    res_reset(c.R13);
    rvs_reset(c.Vin);
    rvs_reset(c.Vbias);
    pol_reset(c.I1);
    ser_reset(c.S1);
    ser_reset(c.S2);
    ser_reset(c.S3);
    par_reset(c.P1);
    c.D_a = c.D_b = 0.0f;
}

inline void clip_init(Dsp &d)
{
    ClipWdf &c = d.clip;
    const float fs_os = 2.0f * d.fs;
    cap_init(c.C9, 1.0e-6f, fs_os);
    cap_init(c.C10, 1.0e-6f, fs_os);
    res_init(c.R13, 1000.0f);
    rvs_init(c.Vin, 1.0e-9f);
    rvs_init(c.Vbias, 47000.0f);

    pol_calc(c.I1, c.Vin.R);
    ser_calc(c.S1, c.I1.R, c.C9.R);
    ser_calc(c.S2, c.S1.R, c.R13.R);
    ser_calc(c.S3, c.C10.R, c.Vbias.R);
    par_calc(c.P1, c.S2.G, c.S3.G);

    c.D_Is = 15.0e-6f;
    c.D_Vt = 0.02585f;
    c.D_oneOverVt = 1.0f / c.D_Vt;
    c.D_R_Is = c.P1.R * c.D_Is;
    c.D_R_Is_over_Vt = c.D_R_Is * c.D_oneOverVt;
    c.D_logR_Is_over_Vt = resona_logf(c.D_R_Is_over_Vt);
    clip_clear(c);
}

inline float clip_process(ClipWdf &c, float x)
{
    c.Vin.Vs = x;
    c.D_a = clip_p1_ref(c);
    float db = clip_diode_ref(c);
    clip_p1_inc(c, db);
    return 0.5f * c.C10.G * (c.C10.a - c.C10.b);
}

// ---------------------------------------------------------------------------
// FF2 side-chain WDF tree
//   S1=Ser(C12,R18), P1=Par(S1,R17), S2=Ser(C11,R15), S3=Ser(S2,R16),
//   P2=Par(S3,P1), P3=Par(P2,RVBot), S4=Ser(P3,RVTop),
//   S5=Ser(C6,R9), P4=Par(S4,S5), P5=Par(P4,R8), S6=Ser(P5,Vbias),
//   P6=Par(R5,C4), S7=Ser(P6,S6), I1=Inv(S7), Vin=Ideal(I1)
// ---------------------------------------------------------------------------
inline float ff_s1_ref(Ff2Wdf &f)
{
    float r1 = cap_ref(f.C12);
    float r2 = res_ref(f.R18);
    f.S1.b = -(r1 + r2);
    return f.S1.b;
}

inline void ff_s1_inc(Ff2Wdf &f, float x)
{
    float b1 = f.C12.b - f.S1.r1 * (x + f.C12.b + f.R18.b);
    cap_inc(f.C12, b1);
    res_inc(f.R18, -(x + b1));
    f.S1.a = x;
}

inline float ff_p1_ref(Ff2Wdf &f)
{
    float r1 = ff_s1_ref(f);
    float r2 = res_ref(f.R17);
    f.P1.bDiff = r2 - r1;
    f.P1.bTemp = -f.P1.r1 * f.P1.bDiff;
    f.P1.b = r2 + f.P1.bTemp;
    return f.P1.b;
}

inline void ff_p1_inc(Ff2Wdf &f, float x)
{
    float b2 = x + f.P1.bTemp;
    ff_s1_inc(f, f.P1.bDiff + b2);
    res_inc(f.R17, b2);
    f.P1.a = x;
}

inline float ff_s2_ref(Ff2Wdf &f)
{
    float r1 = cap_ref(f.C11);
    float r2 = res_ref(f.R15);
    f.S2.b = -(r1 + r2);
    return f.S2.b;
}

inline void ff_s2_inc(Ff2Wdf &f, float x)
{
    float b1 = f.C11.b - f.S2.r1 * (x + f.C11.b + f.R15.b);
    cap_inc(f.C11, b1);
    res_inc(f.R15, -(x + b1));
    f.S2.a = x;
}

inline float ff_s3_ref(Ff2Wdf &f)
{
    float r1 = ff_s2_ref(f);
    float r2 = res_ref(f.R16);
    f.S3.b = -(r1 + r2);
    return f.S3.b;
}

inline void ff_s3_inc(Ff2Wdf &f, float x)
{
    float b1 = f.S2.b - f.S3.r1 * (x + f.S2.b + f.R16.b);
    ff_s2_inc(f, b1);
    res_inc(f.R16, -(x + b1));
    f.S3.a = x;
}

inline float ff_p2_ref(Ff2Wdf &f)
{
    float r1 = ff_s3_ref(f);
    float r2 = ff_p1_ref(f);
    f.P2.bDiff = r2 - r1;
    f.P2.bTemp = -f.P2.r1 * f.P2.bDiff;
    f.P2.b = r2 + f.P2.bTemp;
    return f.P2.b;
}

inline void ff_p2_inc(Ff2Wdf &f, float x)
{
    float b2 = x + f.P2.bTemp;
    float b1 = f.P2.bDiff + b2;
    ff_s3_inc(f, b1);
    ff_p1_inc(f, b2);
    f.P2.a = x;
}

inline float ff_p3_ref(Ff2Wdf &f)
{
    float r1 = ff_p2_ref(f);
    float r2 = res_ref(f.RVBot);
    f.P3.bDiff = r2 - r1;
    f.P3.bTemp = -f.P3.r1 * f.P3.bDiff;
    f.P3.b = r2 + f.P3.bTemp;
    return f.P3.b;
}

inline void ff_p3_inc(Ff2Wdf &f, float x)
{
    float b2 = x + f.P3.bTemp;
    ff_p2_inc(f, f.P3.bDiff + b2);
    res_inc(f.RVBot, b2);
    f.P3.a = x;
}

inline float ff_s4_ref(Ff2Wdf &f)
{
    float r1 = ff_p3_ref(f);
    float r2 = res_ref(f.RVTop);
    f.S4.b = -(r1 + r2);
    return f.S4.b;
}

inline void ff_s4_inc(Ff2Wdf &f, float x)
{
    float b1 = f.P3.b - f.S4.r1 * (x + f.P3.b + f.RVTop.b);
    ff_p3_inc(f, b1);
    res_inc(f.RVTop, -(x + b1));
    f.S4.a = x;
}

inline float ff_s5_ref(Ff2Wdf &f)
{
    float r1 = cap_ref(f.C6);
    float r2 = res_ref(f.R9);
    f.S5.b = -(r1 + r2);
    return f.S5.b;
}

inline void ff_s5_inc(Ff2Wdf &f, float x)
{
    float b1 = f.C6.b - f.S5.r1 * (x + f.C6.b + f.R9.b);
    cap_inc(f.C6, b1);
    res_inc(f.R9, -(x + b1));
    f.S5.a = x;
}

inline float ff_p4_ref(Ff2Wdf &f)
{
    float r1 = ff_s4_ref(f);
    float r2 = ff_s5_ref(f);
    f.P4.bDiff = r2 - r1;
    f.P4.bTemp = -f.P4.r1 * f.P4.bDiff;
    f.P4.b = r2 + f.P4.bTemp;
    return f.P4.b;
}

inline void ff_p4_inc(Ff2Wdf &f, float x)
{
    float b2 = x + f.P4.bTemp;
    float b1 = f.P4.bDiff + b2;
    ff_s4_inc(f, b1);
    ff_s5_inc(f, b2);
    f.P4.a = x;
}

inline float ff_p5_ref(Ff2Wdf &f)
{
    float r1 = ff_p4_ref(f);
    float r2 = res_ref(f.R8);
    f.P5.bDiff = r2 - r1;
    f.P5.bTemp = -f.P5.r1 * f.P5.bDiff;
    f.P5.b = r2 + f.P5.bTemp;
    return f.P5.b;
}

inline void ff_p5_inc(Ff2Wdf &f, float x)
{
    float b2 = x + f.P5.bTemp;
    ff_p4_inc(f, f.P5.bDiff + b2);
    res_inc(f.R8, b2);
    f.P5.a = x;
}

inline float ff_s6_ref(Ff2Wdf &f)
{
    float r1 = ff_p5_ref(f);
    float r2 = rvs_ref(f.Vbias);
    f.S6.b = -(r1 + r2);
    return f.S6.b;
}

inline void ff_s6_inc(Ff2Wdf &f, float x)
{
    float b1 = f.P5.b - f.S6.r1 * (x + f.P5.b + f.Vbias.b);
    ff_p5_inc(f, b1);
    rvs_inc(f.Vbias, -(x + b1));
    f.S6.a = x;
}

inline float ff_p6_ref(Ff2Wdf &f)
{
    float r1 = res_ref(f.R5);
    float r2 = cap_ref(f.C4);
    f.P6.bDiff = r2 - r1;
    f.P6.bTemp = -f.P6.r1 * f.P6.bDiff;
    f.P6.b = r2 + f.P6.bTemp;
    return f.P6.b;
}

inline void ff_p6_inc(Ff2Wdf &f, float x)
{
    float b2 = x + f.P6.bTemp;
    res_inc(f.R5, f.P6.bDiff + b2);
    cap_inc(f.C4, b2);
    f.P6.a = x;
}

inline float ff_s7_ref(Ff2Wdf &f)
{
    float r1 = ff_p6_ref(f);
    float r2 = ff_s6_ref(f);
    f.S7.b = -(r1 + r2);
    return f.S7.b;
}

inline void ff_s7_inc(Ff2Wdf &f, float x)
{
    float b1 = f.P6.b - f.S7.r1 * (x + f.P6.b + f.S6.b);
    ff_p6_inc(f, b1);
    ff_s6_inc(f, -(x + b1));
    f.S7.a = x;
}

inline float ff_i1_ref(Ff2Wdf &f)
{
    f.I1.b = -ff_s7_ref(f);
    return f.I1.b;
}

inline void ff_i1_inc(Ff2Wdf &f, float x)
{
    f.I1.a = x;
    ff_s7_inc(f, -x);
}

inline void ff2_clear(Ff2Wdf &f)
{
    cap_reset(f.C4);
    cap_reset(f.C6);
    cap_reset(f.C11);
    cap_reset(f.C12);
    res_reset(f.R5);
    res_reset(f.R8);
    res_reset(f.R9);
    res_reset(f.R15);
    res_reset(f.R16);
    res_reset(f.R17);
    res_reset(f.R18);
    res_reset(f.RVTop);
    res_reset(f.RVBot);
    rvs_reset(f.Vbias);
    ser_reset(f.S1);
    ser_reset(f.S2);
    ser_reset(f.S3);
    ser_reset(f.S4);
    ser_reset(f.S5);
    ser_reset(f.S6);
    ser_reset(f.S7);
    par_reset(f.P1);
    par_reset(f.P2);
    par_reset(f.P3);
    par_reset(f.P4);
    par_reset(f.P5);
    par_reset(f.P6);
    pol_reset(f.I1);
    f.Vin_a = f.Vin_b = f.Vin_Vs = 0.0f;
}

inline void ff2_set_gain(Dsp &d, float gain)
{
    Ff2Wdf &f = d.ff2;
    float rt = gain * 100000.0f;
    float rb = (1.0f - gain) * 100000.0f;
    if (rt < 1.0f) rt = 1.0f;
    if (rb < 1.0f) rb = 1.0f;
    f.RVTop.R = rt;
    f.RVTop.G = 1.0f / rt;
    f.RVBot.R = rb;
    f.RVBot.G = 1.0f / rb;

    par_calc(f.P3, f.P2.G, f.RVBot.G);
    ser_calc(f.S4, f.P3.R, f.RVTop.R);
    par_calc(f.P4, f.S4.G, f.S5.G);
    par_calc(f.P5, f.P4.G, f.R8.G);
    ser_calc(f.S6, f.P5.R, f.Vbias.R);
    ser_calc(f.S7, f.P6.R, f.S6.R);
    pol_calc(f.I1, f.S7.R);
}

inline void ff2_init(Dsp &d)
{
    Ff2Wdf &f = d.ff2;
    cap_init(f.C4, 68.0e-9f, d.fs);
    cap_init(f.C6, 390.0e-9f, d.fs);
    cap_init(f.C11, 2.2e-9f, d.fs);
    cap_init(f.C12, 27.0e-9f, d.fs);
    res_init(f.R5, 5100.0f);
    res_init(f.R8, 1500.0f);
    res_init(f.R9, 1000.0f);
    res_init(f.RVTop, 50000.0f);
    res_init(f.RVBot, 50000.0f);
    res_init(f.R15, 22000.0f);
    res_init(f.R16, 47000.0f);
    res_init(f.R17, 27000.0f);
    res_init(f.R18, 12000.0f);
    rvs_init(f.Vbias, 1.0e-9f);

    ser_calc(f.S1, f.C12.R, f.R18.R);
    par_calc(f.P1, f.S1.G, f.R17.G);
    ser_calc(f.S2, f.C11.R, f.R15.R);
    ser_calc(f.S3, f.S2.R, f.R16.R);
    par_calc(f.P2, f.S3.G, f.P1.G);
    par_calc(f.P3, f.P2.G, f.RVBot.G);
    ser_calc(f.S4, f.P3.R, f.RVTop.R);
    ser_calc(f.S5, f.C6.R, f.R9.R);
    par_calc(f.P4, f.S4.G, f.S5.G);
    par_calc(f.P5, f.P4.G, f.R8.G);
    ser_calc(f.S6, f.P5.R, f.Vbias.R);
    par_calc(f.P6, f.R5.G, f.C4.G);
    ser_calc(f.S7, f.P6.R, f.S6.R);
    pol_calc(f.I1, f.S7.R);
    ff2_clear(f);
}

inline float ff2_process(Ff2Wdf &f, float x)
{
    f.Vin_Vs = x;
    f.Vin_a = ff_i1_ref(f);
    float vin_b = -f.Vin_a + 2.0f * f.Vin_Vs;
    f.Vin_b = vin_b;
    ff_i1_inc(f, vin_b);
    return 0.5f * f.R16.G * (f.R16.a - f.R16.b);
}

// ---------------------------------------------------------------------------
// IIR filters and coefficient calculations
// ---------------------------------------------------------------------------
inline void iir1_reset(IIR1 &f)
{
    f.z1 = 0.0f;
}

inline float iir1_process(IIR1 &f, float x)
{
    float y = f.z1 + x * f.b0;
    f.z1 = x * f.b1 - y * f.a1;
    flush_tiny(f.z1);
    return y;
}

inline void iir2_reset(IIR2 &f)
{
    f.z1 = f.z2 = 0.0f;
}

inline float iir2_process(IIR2 &f, float x)
{
    float y = f.z1 + x * f.b0;
    f.z1 = f.z2 + x * f.b1 - y * f.a1;
    f.z2 = x * f.b2 - y * f.a2;
    flush_tiny(f.z1);
    flush_tiny(f.z2);
    return y;
}

// First-order analog (bs0*s + bs1)/(as0*s + as1) with K = 2*fs.
inline void bilinear1(IIR1 &f, float bs0, float bs1, float as0, float as1,
                      float K)
{
    float a0 = as0 * K + as1;
    f.b0 = (bs0 * K + bs1) / a0;
    f.b1 = (-bs0 * K + bs1) / a0;
    f.a1 = (-as0 * K + as1) / a0;
}

inline void calc_input_buffer(Dsp &d)
{
    const float R1 = 10000.0f;
    const float R2 = 1000000.0f;
    const float C1 = 0.1e-6f;
    bilinear1(d.input_buf, C1 * R2, 0.0f, C1 * (R1 + R2), 1.0f, 2.0f * d.fs);
}

inline void calc_summing(Dsp &d)
{
    const float R20 = 392000.0f;
    const float C13 = 820.0e-12f;
    bilinear1(d.summing, 0.0f, R20, C13 * R20, 1.0f, 2.0f * d.fs);
}

inline void calc_amp(Dsp &d, float curR10b)
{
    const float C7 = 82.0e-9f;
    const float C8 = 390.0e-12f;
    const float R11 = 15000.0f;
    const float R12 = 422000.0f;

    const float a0s = C7 * C8 * curR10b * R11 * R12;
    const float a1s = C7 * curR10b * R11 + C8 * R12 * (curR10b + R11);
    const float a2s = curR10b + R11;
    const float b0s = a0s;
    const float b1s = C7 * R11 * R12 + a1s;
    const float b2s = R12 + a2s;

    // For the whole control range the pole radicand is non-negative, so the
    // original calcPoleFreq() returns wc = 0 and K = 2*fs.
    const float K = 2.0f * d.fs;
    const float KSq = K * K;
    const float a0 = a0s * KSq + a1s * K + a2s;

    d.amp.b0 = (b0s * KSq + b1s * K + b2s) / a0;
    d.amp.b1 = 2.0f * (b2s - b0s * KSq) / a0;
    d.amp.b2 = (b0s * KSq - b1s * K + b2s) / a0;
    d.amp.a1 = 2.0f * (a2s - a0s * KSq) / a0;
    d.amp.a2 = (a0s * KSq - a1s * K + a2s) / a0;
}

inline void calc_tone(Dsp &d, float treble)
{
    const float Rpot = 10000.0f;
    const float C = 3.9e-9f;
    const float G1 = 1.0f / 100000.0f;
    const float G2 = 1.0f / (1800.0f + (1.0f - treble) * Rpot);
    const float G3 = 1.0f / (4700.0f + treble * Rpot);
    const float G4 = 1.0f / 100000.0f;

    const float bs0 = C * (G1 + G2);
    const float bs1 = G1 * (G2 + G3);
    const float as0 = C * (G3 - G4);
    const float as1 = -G4 * (G2 + G3);

    const float K = d.tone_K;
    const float a0 = as0 * K + as1;
    const float bU0 = (bs0 * K + bs1) / a0;
    const float bU1 = (-bs0 * K + bs1) / a0;
    const float aU1 = (-as0 * K + as1) / a0;

    d.tone.b0 = bU0 / aU1;
    d.tone.b1 = bU1 / aU1;
    d.tone.a1 = 1.0f / aU1;
}

inline void calc_output(Dsp &d, float level)
{
    level = clampf(level, 0.00001f, 1.0f);
    const float R1 = 560.0f + (1.0f - level) * 10000.0f;
    const float R2 = level * 10000.0f + 1.0f;
    const float C1 = 4.7e-6f;
    bilinear1(d.out_stage, C1 * R2, 0.0f, C1 * (R1 + R2), 1.0f, 2.0f * d.fs);
}

inline void calc_dc_blocker(Dsp &d)
{
    const float f = 35.0f;
    const float s = resona_sinf(RESONA_PI * f / d.fs);
    const float c = resona_cosf(RESONA_PI * f / d.fs);
    const float n = s / c; // tan(pi * f / fs)
    const float n2 = n * n;
    const float invQ = 1.4142135623730951f; // sqrt(2), Q = 1/sqrt(2)
    const float c1 = 1.0f / (1.0f + invQ * n + n2);

    d.dc_block.b0 = c1;
    d.dc_block.b1 = -2.0f * c1;
    d.dc_block.b2 = c1;
    d.dc_block.a1 = 2.0f * c1 * (n2 - 1.0f);
    d.dc_block.a2 = c1 * (1.0f - invQ * n + n2);
}

// ---------------------------------------------------------------------------
// 2x oversampling polyphase allpass filters (maximum quality, JUCE design)
// ---------------------------------------------------------------------------
const float kUpCoeffs[7] = {
    // direct path (even indices), then delayed path (odd indices)
    0.045728148016233122f, 0.33250111173947311f, 0.66320202241939952f,
    0.93385580374462795f,  0.16808754571240941f, 0.50448575028293285f,
    0.80378086791112258f,
};

const float kDownCoeffs[6] = {
    // direct path (even indices), then delayed path (odd indices)
    0.054217525755190787f, 0.38308732729094908f, 0.74872094443642634f,
    0.19679796981431272f,  0.57313641114809111f, 0.91429370968501700f,
};

inline void os_clear(Polyphase2x &os)
{
    for (int i = 0; i < 7; ++i) {
        os.up_state[i] = 0.0f;
    }
    for (int i = 0; i < 6; ++i) {
        os.down_state[i] = 0.0f;
    }
    os.down_delay = 0.0f;
}

inline void os_up(Polyphase2x &os, float x, float &even, float &odd)
{
    float v = x;
    for (int n = 0; n < 4; ++n) {
        float alpha = kUpCoeffs[n];
        float o = alpha * v + os.up_state[n];
        os.up_state[n] = v - alpha * o;
        v = o;
    }
    even = v;

    v = x;
    for (int n = 4; n < 7; ++n) {
        float alpha = kUpCoeffs[n];
        float o = alpha * v + os.up_state[n];
        os.up_state[n] = v - alpha * o;
        v = o;
    }
    odd = v;
}

inline float os_down(Polyphase2x &os, float even, float odd)
{
    float v = even;
    for (int n = 0; n < 3; ++n) {
        float alpha = kDownCoeffs[n];
        float o = alpha * v + os.down_state[n];
        os.down_state[n] = v - alpha * o;
        v = o;
    }
    const float directOut = v;

    v = odd;
    for (int n = 3; n < 6; ++n) {
        float alpha = kDownCoeffs[n];
        float o = alpha * v + os.down_state[n];
        os.down_state[n] = v - alpha * o;
        v = o;
    }
    const float out = (os.down_delay + directOut) * 0.5f;
    os.down_delay = v;
    flush_tiny(os.down_delay);
    return out;
}

// ---------------------------------------------------------------------------
// Parameter smoothing (same 50 ms linear/multiplicative ramps as the plugin)
// ---------------------------------------------------------------------------
inline void smooth_lin_init(SmoothLin &s, float value)
{
    s.current = s.target = value;
    s.step = 0.0f;
    s.countdown = 0;
}

inline void smooth_lin_set(SmoothLin &s, float value, int steps)
{
    if (value == s.target) {
        return;
    }
    s.target = value;
    if (steps <= 0) {
        s.current = value;
        s.step = 0.0f;
        s.countdown = 0;
        return;
    }
    s.countdown = steps;
    s.step = (s.target - s.current) / (float)steps;
}

inline float smooth_lin_next(SmoothLin &s)
{
    if (s.countdown <= 0) {
        return s.target;
    }
    --s.countdown;
    if (s.countdown > 0) {
        s.current += s.step;
    } else {
        s.current = s.target;
    }
    return s.current;
}

inline void smooth_mul_init(SmoothMul &s, float value)
{
    s.current = s.target = value;
    s.step = 1.0f;
    s.countdown = 0;
}

inline void smooth_mul_set(SmoothMul &s, float value, int steps)
{
    if (value == s.target) {
        return;
    }
    s.target = value;
    if (steps <= 0) {
        s.current = value;
        s.step = 1.0f;
        s.countdown = 0;
        return;
    }
    s.countdown = steps;
    s.step = resona_expf((resona_logf(value) - resona_logf(s.current)) /
                         (float)steps);
}

inline float smooth_mul_next(SmoothMul &s)
{
    if (s.countdown <= 0) {
        return s.target;
    }
    --s.countdown;
    if (s.countdown > 0) {
        s.current *= s.step;
    } else {
        s.current = s.target;
    }
    return s.current;
}

} // namespace

// ---------------------------------------------------------------------------
// Public module entry points
// ---------------------------------------------------------------------------
void dsp_init(Dsp &d, float sample_rate)
{
    d.fs = sample_rate > 0.0f ? sample_rate : 48000.0f;
    int ramp = (int)(0.05f * d.fs);
    if (ramp < 1) {
        ramp = 1;
    }
    d.ramp_samples = ramp;

    // Tone filter frequency-warping constant (fixed per sample rate).
    const float wc = (1.0f / 100000.0f) / 3.9e-9f;
    const float x = wc / (2.0f * d.fs);
    const float t = resona_sinf(x) / resona_cosf(x);
    d.tone_K = wc / t;

    calc_input_buffer(d);
    iir1_reset(d.input_buf);

    preamp_init(d);
    preamp_set_gain(d, 0.5f);

    smooth_mul_init(d.amp_r10b, 52000.0f);
    calc_amp(d, d.amp_r10b.current);
    iir2_reset(d.amp);

    clip_init(d);

    ff2_init(d);
    ff2_set_gain(d, 0.5f);

    calc_summing(d);
    iir1_reset(d.summing);

    smooth_lin_init(d.treble_smooth, 0.5f);
    calc_tone(d, d.treble_smooth.current);
    iir1_reset(d.tone);

    smooth_mul_init(d.level_smooth, 0.5f);
    calc_output(d, d.level_smooth.current);
    iir1_reset(d.out_stage);

    calc_dc_blocker(d);
    iir2_reset(d.dc_block);

    os_clear(d.os);
}

void dsp_reset(Dsp &d)
{
    iir1_reset(d.input_buf);
    preamp_clear(d.pre);
    iir2_reset(d.amp);
    clip_clear(d.clip);
    os_clear(d.os);
    ff2_clear(d.ff2);
    iir1_reset(d.summing);
    iir1_reset(d.tone);
    iir1_reset(d.out_stage);
    iir2_reset(d.dc_block);

    // Snap control smoothers to their targets and rebuild the affected filters.
    d.amp_r10b.current = d.amp_r10b.target;
    d.amp_r10b.step = 1.0f;
    d.amp_r10b.countdown = 0;
    calc_amp(d, d.amp_r10b.current);

    d.treble_smooth.current = d.treble_smooth.target;
    d.treble_smooth.step = 0.0f;
    d.treble_smooth.countdown = 0;
    calc_tone(d, d.treble_smooth.current);

    d.level_smooth.current = d.level_smooth.target;
    d.level_smooth.step = 1.0f;
    d.level_smooth.countdown = 0;
    calc_output(d, d.level_smooth.current);
}

void dsp_param(Dsp &d, uint32_t index, float value)
{
    float v = clampf(value * 0.01f, 0.0f, 1.0f);
    switch (index) {
    case P_GAIN: {
        preamp_set_gain(d, v);
        ff2_set_gain(d, v);
        float r10b = (1.0f - v) * 100000.0f + 2000.0f;
        r10b = clampf(r10b, 2000.0f, 102000.0f);
        smooth_mul_set(d.amp_r10b, r10b, d.ramp_samples);
        break;
    }
    case P_TREBLE:
        smooth_lin_set(d.treble_smooth, v, d.ramp_samples);
        break;
    case P_LEVEL: {
        v = clampf(v, 0.00001f, 1.0f);
        smooth_mul_set(d.level_smooth, v, d.ramp_samples);
        break;
    }
    default:
        break;
    }
}

void dsp_process(Dsp &d, const float *in, float *out, uint32_t frames)
{
    for (uint32_t i = 0; i < frames; ++i) {
        float xin = in[i];
        if (xin != xin) {
            xin = 0.0f;
        }

        // Input buffer.
        float x = iir1_process(d.input_buf, xin * 0.5f);
        x = clampf(x, -4.5f, 4.5f);
        const float x_side = x;

        // Pre-amp and FF1 current output.
        float pre_out, ff1;
        preamp_process(d.pre, x, pre_out, ff1);

        // Amplifier stage with smoothed gain resistance.
        if (d.amp_r10b.countdown > 0) {
            calc_amp(d, smooth_mul_next(d.amp_r10b));
        }
        float amp_out = iir2_process(d.amp, pre_out);
        amp_out = clampf(amp_out, -4.5f, 4.5f);

        // 2x oversampled diode clipping stage.
        float up_even, up_odd;
        os_up(d.os, amp_out, up_even, up_odd);
        up_even = clip_process(d.clip, up_even);
        up_odd = clip_process(d.clip, up_odd);
        const float clip_out = os_down(d.os, up_even, up_odd);

        // FF2 side chain and summing amplifier.
        const float ff2_out = ff2_process(d.ff2, x_side);
        float y = clip_out + ff1 + ff2_out;
        y = iir1_process(d.summing, y);
        y = clampf(y, -13.1f, 11.7f);

        // Tone stack.
        if (d.treble_smooth.countdown > 0) {
            calc_tone(d, smooth_lin_next(d.treble_smooth));
        }
        y = iir1_process(d.tone, y);
        y = -y;
        y = clampf(y, -13.1f, 11.7f);

        // Output level control.
        if (d.level_smooth.countdown > 0) {
            calc_output(d, smooth_mul_next(d.level_smooth));
        }
        y = iir1_process(d.out_stage, y);

        // 35 Hz DC blocker.
        y = iir2_process(d.dc_block, y);
        if (y != y) {
            y = 0.0f;
        }
        out[i] = y;
    }
}
