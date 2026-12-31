#pragma once
#include <stdint.h>
typedef int64_t AirTestHelper(int64_t, int64_t, int64_t, int64_t, int64_t, int64_t, int64_t, double, double);
int64_t AirTest_emulate(const void *, uint32_t, const void *, AirTestHelper *, int64_t, int64_t, int64_t);
