/// Our own declarations for the port.
/// Words that the files with emitters of Baseline share. Only for jsc/jit/JIT*.c.
#ifndef LOKMA_JIT_EMITTERS_H
#define LOKMA_JIT_EMITTERS_H
#include "baseline.h"
#include "options.h"
#include "profile.h"
#include "thunks.h"
#include "AssemblyHelpers.h"
#include <assert.h>

#define OPERAND(n) (i->operands[n])
#define EMIT(name) void JIT_emit_op_##name(JIT *jit, const JSInstruction *i)
#define EMIT_SLOW(name) void JIT_emitSlow_op_##name(JIT *jit, const JSInstruction *i)
static inline Imm imm(int64_t value) { return TrustedImm(value); }
/// OptionsList.h of JavaScriptCore; options.h has no row for it yet.
enum { maximumInlineStringSwitchCaseCount = 64 };
#endif
