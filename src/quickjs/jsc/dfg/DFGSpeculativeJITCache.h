/// Our own declarations for the port.
/// The way of the DFG's families to a cache for an access by value. The body stands beside the other caches, in DFGSpeculativeJITAccess.c.
#pragma once
#include "dfg_codegen.h"
#include "inline_cache.h"

/// Everything is flushed and `result` is the register of C's results (InvalidReg: none). `values`: base, key and, for a store, the value; they are brought to the registers of Baseline.
/// `mayBeNoCell`: a base that is no cell goes to the slow operation at once. `keyType`: what is proved of the key, for propertyIsString and its kin.
void DFGSpeculativeJIT_emitCacheByVal(DFGSpeculativeJIT *j, AccessType type, GPRReg result, uint32_t count, const GPRReg *values, bool mayBeNoCell, SpeculatedType keyType);
