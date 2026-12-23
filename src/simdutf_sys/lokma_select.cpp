#if defined(LOKMA_QUICKJS)
#include <simdutf.h>
#else
#include "wtf/SIMDUTF.h"
#endif

static const simdutf::implementation* lokma_simdutf_first;

/// Gives the choice by processor back. A program that was cut without the variants for AVX2 and AVX-512 has nothing in the
/// place of this function (`src/lokma/cut/conditions.txt`), and so stays with the plain one.
extern "C" __attribute__((noinline, used)) void lokma_simdutf_use_fast()
{
    simdutf::get_active_implementation() = lokma_simdutf_first;
}

/// Comes before the first use of simdutf in the process.
extern "C" void lokma_simdutf_start()
{
    lokma_simdutf_first = simdutf::get_active_implementation();
    simdutf::get_active_implementation() = simdutf::get_available_implementations()["westmere"];
    lokma_simdutf_use_fast();
}
