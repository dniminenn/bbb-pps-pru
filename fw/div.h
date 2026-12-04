// SPDX-License-Identifier: MIT-0
// Integer division: the Cortex-A8 has no divide instruction and nothing is
// linked in to supply one. divrt.S hands the compiler's calls to these.
#pragma once
#include <stdint.h>

/* Division by zero gives quotient 0 and the dividend as remainder. */
uint32_t div_u32(uint32_t n, uint32_t d, uint32_t* rem);
int32_t div_s32(int32_t n, int32_t d, int32_t* rem);
uint64_t div_u64(uint64_t n, uint64_t d, uint64_t* rem);
int64_t div_s64(int64_t n, int64_t d, int64_t* rem);
