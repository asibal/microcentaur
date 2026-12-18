// params.h: the parameters of Micro Centaur, in one place.
#ifndef PARAMS_H
#define PARAMS_H

#include <stdint.h>

#include <resona/module.h>

// One name per parameter, in the order of kParams. Keep P_COUNT last.
enum Param : uint32_t {
    P_GAIN,
    P_TREBLE,
    P_LEVEL,
    P_COUNT,
};

// name (12 characters at most), minimum, maximum, default, unit
const resona_param kParams[P_COUNT] = {
    {"GAIN",    0.0f, 100.0f, 50.0f, "%"},
    {"TREBLE",  0.0f, 100.0f, 50.0f, "%"},
    {"LEVEL",   0.0f, 100.0f, 50.0f, "%"},
};

#endif
