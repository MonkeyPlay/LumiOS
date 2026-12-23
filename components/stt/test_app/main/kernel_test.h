#pragma once
#include <stdbool.h>

#ifdef __cplusplus
extern "C"
#endif
// Runs every SIMD kernel on random data and compares with a plain loop
bool kernels_match_reference(void);
