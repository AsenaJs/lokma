/// What quickjs.c includes at its end: the second form needs the whole engine above it. T2_MAKE_STENCILS compiles the operations four
/// times more with unknown operands, for each of the first two operands borrowed or taken over.
#include "t2_kinds.h"
#include "t2_run.h"
#ifndef T2_NATIVE
#include "t2_ops.h"
#endif
#ifdef T2_MAKE_STENCILS
#include "t2_far.h"
extern char T2_HOLE_A[], T2_HOLE_B[], T2_HOLE_D[], T2_HOLE_X[], T2_HOLE_P[];
extern T2_CC JSValue T2_HOLE_NEXT(T2_PARAMS);
extern T2_CC JSValue T2_HOLE_JUMP(T2_PARAMS);
extern int T2_HOLE_CALL(JSContext *ctx, JSStackFrame *sf, JSValue *sp, const uint8_t *pc);
#define T2_STENCILS 0
#include "t2_ops.h"
#undef T2_STENCILS
#define T2_STENCILS 1
#include "t2_ops.h"
#undef T2_STENCILS
#define T2_STENCILS 2
#include "t2_ops.h"
#undef T2_STENCILS
#define T2_STENCILS 3
#include "t2_ops.h"
#endif
#include "t2_build.h"
#include "t2_inline.h"
#include "../jit2/jit2.h"
#ifdef T2_MAKE_STENCILS
#include "t2_layout.h"
#define X_(expression) (int32_t)(expression),
__attribute__((used)) static const int32_t t2_layout[] = { T2_LAYOUT(X_) };
#undef X_
#endif
#undef S
#undef SA
#undef SB
#undef SD
#undef A
#undef B
#undef D
#undef X
#undef P
#undef AT
#undef IC
#undef VALUE
#undef PTR
#undef NEXT
#undef JUMP
#undef THROW
#undef FREE
#undef HELPER
#undef AFTER
#undef FAILED
#undef QUESTION
#undef COMPARISON
