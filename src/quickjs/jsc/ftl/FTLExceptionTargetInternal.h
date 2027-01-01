/// Shared layout for FTLExceptionTarget.c and the lowering, after ftl/FTLExceptionTarget.h (two-clause BSD).
#ifndef LOKMA_FTL_EXCEPTION_TARGET_INTERNAL_H
#define LOKMA_FTL_EXCEPTION_TARGET_INTERNAL_H
#include "ftl.h"
struct FTLExceptionTarget { FTLState *state; bool isDefaultHandler; uint32_t exitIndex; };
#endif
