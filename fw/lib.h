// SPDX-License-Identifier: MIT-0
#pragma once
#include <stddef.h>
#include <stdint.h>

#if __STDC_HOSTED__
#include <string.h>
#else
void* memcpy(void* d, const void* s, size_t n);
void* memset(void* d, int c, size_t n);
int memcmp(const void* x, const void* y, size_t n);
#endif

/* bounded text output: writes stop silently at the end of the buffer */
struct ob { char* p; char* e; };
void ob_s(struct ob* o, const char* s);
void ob_d(struct ob* o, int64_t v);
void ob_x(struct ob* o, uint32_t v);
void ob_kv(struct ob* o, const char* k, int64_t v);
/* Returns the position after the number, or 0 if there is none. */
const char* parse_int(const char* s, const char* e, int32_t* v);
/* u / 10 without a runtime division helper; *r gets the remainder. */
uint64_t div10_u64(uint64_t u, uint32_t* r);
